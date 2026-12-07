#include "hal.h"
#include "s5l8730_regs.h"
#include "audio_codecs.h"
#include <string.h>

/* External FAT32 file helpers from hal_storage.c */
extern int  hal_fs_open(const char *path);
extern int  hal_fs_read(int fd, void *buf, size_t count);
extern int  hal_fs_lseek(int fd, int offset, int whence);
extern void hal_fs_close(int fd);
#ifndef SEEK_SET
#define SEEK_SET 0
#endif

/*
 * S5L8730 Real Audio Engine:
 *  - Cirrus CS42L58 codec on I2C0 (0x94 = 7-bit 0x4A), reset GPIO 14.4, MCLK CLKCON4, LDO9 1.8V
 *  - LM48557 piezo speaker amp on I2C1 (0xDE = 7-bit 0x6F), enable GPIO 14.3
 *  - CD3282 ("Mikey") headphone jack detect on I2C1 (0x72 = 7-bit 0x39), reg 0x0C bit 3
 *  - I2S2 TX at 0x3D400000 (pins 12.1 / 12.2 fn 3, gate CG_I2S2)
 *  - PL080 DMAC0 channel 0 (request 0 -> 0x3D400010), 8 circular LLI chunks
 *  - Helix fixed-point integer MP3 decoder
 */

#define CODEC_BUS   0
#define CODEC_ADDR  0x94u
#define SPK_BUS     1
#define SPK_ADDR    0xDEu
#define MIKEY_BUS   1
#define MIKEY_ADDR  0x72u

#define DMA_CH       0
#define RING_CHUNKS  12     /* 12 x 26.1 ms = 313 ms jitter-proof PCM ring! */
#define CHUNK_SAMPS  2304   /* 1152 stereo frames = 2304 int16 halfwords */

typedef struct {
    uint32_t src;
    uint32_t dst;
    uint32_t next;
    uint32_t ctrl;
} __attribute__((packed, aligned(16))) DmacLli;

static int16_t pcm_ring[RING_CHUNKS][CHUNK_SAMPS] __attribute__((aligned(32)));
static DmacLli dma_llis[RING_CHUNKS]              __attribute__((aligned(32)));

static volatile uint32_t dma_played_chunks = 0;
static uint32_t          dma_filled_chunks = 0;
static int               g_audio_ready     = 0;
static int               g_audio_idle_off  = 0;
static int               g_dma_running     = 0;
static int               g_cur_srate       = 44100;
static int               g_volume          = 70;
static int               g_output_mode     = AUDIO_OUT_AUTO;
static int               g_spk_inited      = 0;
static int               g_spk_bus         = SPK_BUS;
static int               g_spk_ack         = 0;
static int               g_mikey_bus       = -1;
static int               g_mikey_inited    = 0;
static uint8_t           g_mikey_id        = 0;
static uint8_t           g_mikey_r0c       = 0;
static int               g_last_hp_state   = -1;
static uint32_t          g_hp_poll_us      = 0;
static uint8_t           g_codec_reg03     = 0xAAu;
static int               g_eq_preset       = 0; /* 0=Normal, 1=Bas, 2=Vokal, 3=Canli */
static int32_t           eq_lp_l = 0, eq_lp_r = 0;
static int32_t           eq_hp_l = 0, eq_hp_r = 0;

/* Multi-format streaming playback state (MP3/WAV/AIFF/FLAC/OGG/OPUS/AAC/M4A) */
static int         mp3_playing    = 0;
static int         mp3_paused     = 0;
static int         mp3_ended      = 0;
static uint8_t     g_spectrum[12] = {0};

/* ---- Codec I2C helpers ---- */
static void codec_wr(uint8_t reg, uint8_t val)
{
    hal_i2c_write_byte(CODEC_BUS, CODEC_ADDR, reg, val);
}

static void codec_wr_pair(uint8_t reg, uint8_t v0, uint8_t v1)
{
    uint8_t buf[2] = { v0, v1 };
    hal_i2c_write(CODEC_BUS, CODEC_ADDR, (uint8_t)(0x80u | reg), buf, 2);
}

static uint8_t codec_rd(uint8_t reg)
{
    uint8_t v = 0;
    hal_i2c_read_byte(CODEC_BUS, CODEC_ADDR, reg, &v);
    return v;
}

static void codec_rmw(uint8_t reg, uint8_t mask, uint8_t val)
{
    uint8_t cur = codec_rd(reg);
    codec_wr(reg, (uint8_t)((cur & ~mask) | (val & mask)));
}

/* ---- Speaker Amp (LM48557 on I2C1/I2C0 0xDE = 7-bit 0x6F) ---- */
static const uint8_t SPK_GAIN_TABLE[21] = {
    0x80, 0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98,
    0x99, 0x9A, 0x9B, 0x9C, 0x9D, 0x9E, 0x9F, 0xBC, 0xBD, 0xBE, 0xBF
};

static int spk_cmd_bus(int bus, uint8_t c)
{
    /* Hardware-verified Apple diagnostics (DxeLM48557.pe+0x494) sends each command
     * byte twice in one transfer [c, c] (len 2), while OSOS sends [c] (len 1).
     * Sending [c, c] works on both 2-byte [reg,val] and 1-byte command LM48557 revs! */
    uint8_t pair[2] = { c, c };
    return hal_i2c_send_raw(bus, SPK_ADDR, pair, 2);
}

static void spk_cmd(uint8_t c)
{
    if (g_spk_ack) {
        spk_cmd_bus(g_spk_bus, c);
    } else {
        /* If not probed yet or neither bus ACKed, write to both I2C1 and I2C0 safely */
        spk_cmd_bus(1, c);
        spk_cmd_bus(0, c);
    }
}

static void spk_init(void)
{
    if (g_spk_inited) return;
    /* Enable speaker amp GPIO 14.3 (port 14 bit 3, DxeLM48557 DevicePowerManagement 0x40):
     * low 2ms -> high 15ms settle for internal charge pump / piezo boost! */
    GPIOCMD = GPIO_PIN(14, 3) | 0xEu;
    hal_udelay(2000);
    GPIOCMD = GPIO_PIN(14, 3) | 0xFu;
    hal_udelay(15000);

    /* Real hardware ACK probe: I2C1 first (rev >= 4), then I2C0 (rev < 4) */
    g_spk_ack = 0;
    if (hal_i2c_probe(1, SPK_ADDR)) {
        g_spk_bus = 1;
        g_spk_ack = 1;
    } else if (hal_i2c_probe(0, SPK_ADDR)) {
        g_spk_bus = 0;
        g_spk_ack = 1;
    } else {
        g_spk_bus = 1;
    }

    /* Exact OSOS + DxeLM48557 LM48557 power-up sequence: 0x03, 3ms, 0x02, 3ms, 0x01, gain */
    spk_cmd(0x03); hal_udelay(3000);
    spk_cmd(0x02); hal_udelay(3000);
    spk_cmd(0x01); hal_udelay(2000);
    spk_cmd(0x9C); /* OSOS default speaker gain index 13 */
    g_spk_inited = 1;
}

/* ---- Clean I2S2 FIFO Reset + MCLK + Sample Rate (hw_docs/audio-i2s.md & audio-codec.md) ---- */
static void mclk_configure_6mhz(void)
{
    /* Enable MCLK pad drive (hw_docs/gpio-pinmux.md: 0x3CF00380 |= 3),
     * gate off, set source 0 (24 MHz OSC) / div 4 = 6 MHz, wait 100 us BEFORE ungating! */
    GPIO_MEMCTRL |= 3u;
    CLKCON4 |= (1u << 15);
    CLKCON4 = (CLKCON4 & ~0x7FFFu) | 3u;
    hal_udelay(100);
    CLKCON4 &= ~(1u << 15);
    hal_udelay(100);
}

static void i2s2_reset_tx_fifo(uint32_t div)
{
    /* Full I2S2 TX reset so leftover odd halfwords can NEVER cause bit/channel slip! */
    I2S2_TXCOM = 0u;
    I2S2_CLKCON = 0u;
    for (int t = 0; t < 2000 && ((I2S2_CLKCON & 2u) == 0u); t++)
        __asm__ volatile("nop");
    I2S2_CLKCON = 1u;
    I2S2_TXCON  = 0x03100099u; /* Apple Nano 5G OSOS + Diag codec mode 1 */
    I2S2_DIV    = div;
    I2S2_RXCON  = 0x00001000u;
}

static void audio_set_samplerate(int hz)
{
    uint32_t div = 136;
    uint8_t  code = 0x0B;

    if      (hz <= 8000)  { div = 750; code = 0x1D; hz = 8000;  }
    else if (hz <= 11025) { div = 544; code = 0x1B; hz = 11025; }
    else if (hz <= 12000) { div = 500; code = 0x19; hz = 12000; }
    else if (hz <= 16000) { div = 375; code = 0x15; hz = 16000; }
    else if (hz <= 22050) { div = 272; code = 0x13; hz = 22050; }
    else if (hz <= 24000) { div = 250; code = 0x11; hz = 24000; }
    else if (hz <= 32000) { div = 125; code = 0x0D; hz = 32000; }
    else if (hz <= 44100) { div = 136; code = 0x0B; hz = 44100; }
    else                  { div = 125; code = 0x09; hz = 48000; }

    g_cur_srate = hz;
    i2s2_reset_tx_fifo(div);
    mclk_configure_6mhz();
    codec_rmw(0x05, 0x1Fu, code);
    hal_udelay(1000);
}

static void audio_apply_volume_and_route(void)
{
    if (!g_audio_ready) return;

    int want_hp  = 0;
    int want_spk = 0;
    if (g_output_mode == AUDIO_OUT_AUTO) {
        int hp = hal_audio_hp_inserted();
        g_last_hp_state = hp;
        want_hp  = hp ? 1 : 0;
        want_spk = hp ? 0 : 1;
    } else {
        want_hp  = (g_output_mode == AUDIO_OUT_HP || g_output_mode == AUDIO_OUT_BOTH);
        want_spk = (g_output_mode == AUDIO_OUT_SPEAKER || g_output_mode == AUDIO_OUT_BOTH);
    }

    /* Bracket route/level changes with codec reg 07 bit 0 (DxeCS42L58.pe+0x668) */
    codec_rmw(0x07, 0x01u, 0x01u);

    /* Codec reg 03: high nibble 0xA0=HP on / 0xF0=HP off; low nibble 0x0A=Line/Spk on / 0x0F=off */
    uint8_t r03 = (uint8_t)((want_hp ? 0xA0u : 0xF0u) | (want_spk ? 0x0Au : 0x0Fu));
    g_codec_reg03 = r03;
    codec_wr(0x03, r03);

    int v255 = (g_volume * 255) / 100;
    if (v255 < 0) v255 = 0;
    if (v255 > 255) v255 = 255;

    /* Headphone volume (audio-codec.md: clamp(-67 + (v*70>>8), -60, 0) & 0x7F; bit7=mute)
     * Keep outputs muted whenever playback is idle/paused to eliminate idle DAC hiss! */
    if (!want_hp || g_volume <= 0 || mp3_paused || !mp3_playing) {
        codec_wr_pair(0x1A, 0xC4u, 0xC4u); /* Muted */
    } else {
        int db = -67 + ((v255 * 70) >> 8);
        if (db < -60) db = -60;
        if (db > 0)   db = 0;
        uint8_t regv = (uint8_t)(db & 0x7F);
        codec_wr_pair(0x1A, regv, regv);
    }

    /* Line-out -> Built-in Piezo Speaker Amp (LM48557) */
    if (!want_spk || g_volume <= 0 || mp3_paused || !mp3_playing) {
        codec_wr_pair(0x1C, 0xC4u, 0xC4u);
        if (g_spk_inited) spk_cmd(0x02); /* muted shutdown */
    } else {
        /* Re-assert speaker enable GPIO 14.3 if powered down during idle */
        GPIOCMD = GPIO_PIN(14, 3) | 0xFu;
        spk_init();
        /* Keep CS42L58 Line-Out clean at 0 dB (0x00) — +6 dB clips the LM48557 piezo amp! */
        codec_wr(0x0F, 0x80u);
        codec_wr(0x12, 0x00u);
        codec_wr(0x13, 0x00u);
        codec_wr(0x18, 0x00u);
        codec_wr(0x19, 0x00u);
        codec_wr_pair(0x1C, 0x00u, 0x00u);

        /* Scale cleanly across Apple OSOS speaker gain range (indices 1..18 = 0x90..0xBD) */
        int idx = 1 + (v255 * 17) / 255;
        if (idx < 1) idx = 1;
        if (idx > 18) idx = 18;
        spk_cmd(0x01); /* operating, unmuted */
        hal_udelay(3000);
        spk_cmd(SPK_GAIN_TABLE[idx]);
    }

    codec_rmw(0x07, 0x01u, 0x00u);
}

/* ---- DMAC0 IRQ Handler (Channel 0 = I2S2 TX circular DMA) ---- */
static void dmac0_irq_handler(void)
{
    uint32_t tc = DMAC0INTTCSTS;
    if (tc & (1u << DMA_CH)) {
        DMAC0INTTCCLR = (1u << DMA_CH);
        dma_played_chunks++;
    }
    uint32_t err = DMAC0INTERRSTS;
    if (err)
        DMAC0INTERRCLR = err;
}

static void dma_stop(void)
{
    if (!g_dma_running) return;
    /* Disable PL080 Ch 0 and wait for active AHB burst to drain cleanly */
    DMAC0_CH(DMA_CH, 0x10) &= ~1u;
    for (int t = 0; t < 20000 && (DMAC0_CH(DMA_CH, 0x10) & (1u << 17)); t++)
        __asm__ volatile("nop");
    DMAC0_CH(DMA_CH, 0x10) = 0u;
    DMAC0INTTCCLR  = (1u << DMA_CH);
    DMAC0INTERRCLR = (1u << DMA_CH);
    I2S2_TXCOM = 0u;
    g_dma_running = 0;
}

static void dma_start_with_prefill(uint32_t prefilled_chunks)
{
    if (g_dma_running) dma_stop();

    /* Clean entire PCM ring to SDRAM before PL080 reads it */
    hal_dcache_clean(pcm_ring, sizeof(pcm_ring));

    /* Build circular PL080 LLI chain matching Rockbox s5l8702/s5l8720 exact parameters:
     * count=CHUNK_SAMPS (2304 halfwords = 1152 stereo frames),
     * SBSize=2 (8), DBSize=1 (4), SWidth=1 (16-bit), DWidth=1 (16-bit),
     * SI=1, DI=0, PROT=7 (PRIV|BUFF|CACH), I=1 (TC IRQ) */
    uint32_t ctrl = (uint32_t)(CHUNK_SAMPS & 0xFFFu)
                  | (2u << 12)   /* SBSize = 8 */
                  | (1u << 15)   /* DBSize = 4 */
                  | (1u << 18)   /* SWidth = 16-bit */
                  | (1u << 21)   /* DWidth = 16-bit */
                  | (1u << 26)   /* SI = 1 */
                  | (7u << 28)   /* PROT = PRIV | BUFF | CACH */
                  | (1u << 31);  /* I = 1 (TC IRQ) */

    for (int i = 0; i < RING_CHUNKS; i++) {
        dma_llis[i].src  = (uint32_t)&pcm_ring[i][0];
        dma_llis[i].dst  = I2S2_TXFIFO_ADDR;
        dma_llis[i].next = (uint32_t)&dma_llis[(i + 1) % RING_CHUNKS];
        dma_llis[i].ctrl = ctrl;
    }
    hal_dcache_clean(dma_llis, sizeof(dma_llis));

    /* Ensure DMAC0 global enable is active */
    hw_clockgate_enable(CG_DMAC0, 1);
    if ((DMAC0CONFIG & 1u) == 0u)
        DMAC0CONFIG = 1u;

    DMAC0_CH(DMA_CH, 0x10) = 0u;
    DMAC0INTTCCLR  = (1u << DMA_CH);
    DMAC0INTERRCLR = (1u << DMA_CH);

    /* Load first LLI into channel 0 */
    DMAC0_CH(DMA_CH, 0x00) = dma_llis[0].src;
    DMAC0_CH(DMA_CH, 0x04) = dma_llis[0].dst;
    DMAC0_CH(DMA_CH, 0x08) = dma_llis[0].next;
    DMAC0_CH(DMA_CH, 0x0C) = dma_llis[0].ctrl;

    dma_played_chunks = 0;
    dma_filled_chunks = prefilled_chunks;

    /* Queue DMA BEFORE starting I2S2 TX (exact Apple OSOS + Rockbox order!) */
    DMAC0_CH(DMA_CH, 0x10) = (1u << 0) | (0u << 6) | (1u << 11) | (1u << 15);
    I2S2_TXCOM = 6u;
    g_dma_running = 1;
}

int hal_audio_init(void)
{
    if (g_audio_ready) return 0;

    /* 1. Power PMU LDO9 to 1800 mV (audio-codec.md) */
    hal_pmu_wr(0x21, 0x06u);
    hal_pmu_wr(0x11, (uint8_t)(hal_pmu_rd(0x11) | 0x04u));
    hal_udelay(2000);

    /* 2. Enable I2S2 & DMAC0 clock gates */
    hw_clockgate_enable(CG_I2S2, 1);
    hw_clockgate_enable(CG_DMAC0, 1);
    hal_udelay(25000); /* 25 ms settle (audio-i2s.md) */

    /* 3. Configure I2S2 pins 12.1 and 12.2 to function 3 (codec mode 1) */
    GPIOCMD = GPIO_PIN(12, 1) | 3u;
    GPIOCMD = GPIO_PIN(12, 2) | 3u;

    /* 4. Configure MCLK (6 MHz OSC0/4 + pad drive) & Codec reset pulse GPIO 14.4 */
    GPIO_MEMCTRL |= 3u;
    CLKCON4 |= (1u << 15);
    CLKCON4 = (CLKCON4 & ~0x7FFFu) | 3u;
    GPIOCMD = GPIO_PIN(14, 4) | 0xEu; /* Reset low */
    hal_udelay(1000);
    CLKCON4 &= ~(1u << 15);           /* MCLK on */
    hal_udelay(100);
    GPIOCMD = GPIO_PIN(14, 4) | 0xFu; /* Reset high */
    hal_udelay(2000);

    /* 5. CS42L58 Pre-Init while powered down (exact Apple OSOS + Rockbox cs42l58.c sequence) */
    g_cur_srate   = 44100;
    g_codec_reg03 = 0xAAu;
    codec_rmw(0x05, 0x1Fu, 0x0Bu); /* 44.1 kHz speed mode BEFORE power-up */
    codec_wr(0x03, 0xAAu);         /* HP & Line power ready for ramp */
    codec_rmw(0x04, 0x20u, 0x20u); /* Codec serial clock master */
    codec_rmw(0x04, 0x0Eu, 0x00u); /* MCLKDIV2=0 (6 MHz), SCLKMCLK=0 */
    codec_rmw(0x04, 0xC0u, 0x00u); /* Standard I2S format */
    codec_rmw(0x04, 0x01u, 0x00u); /* Clear MCLK disable */
    codec_rmw(0x07, 0x1Cu, 0x0Cu); /* ANLGZC | DIGSFT */
    codec_wr(0x0F, 0x80u);         /* PDN_DSP=1, MSTAMUTE=0, MSTBMUTE=0 */
    codec_wr_pair(0x1A, 0xC4u, 0xC4u); /* HP muted -60 dB */
    codec_wr_pair(0x1C, 0xC4u, 0xC4u); /* Line muted -60 dB */

    /* 6. I2S2 controller setup (clean FIFO reset, 44.1 kHz div=136) */
    i2s2_reset_tx_fifo(136u);

    /* 7. CS42L58 Mode 4 power-up ramp + Post-Init DAC playback route (Rockbox cs42l58.c!) */
    codec_rmw(0x07, 0x10u, 0x10u);        /* Ramp bit on */
    codec_rmw(0x02, 0x01u, 0x00u);        /* Clear PDN_CODEC to power up DAC */
    codec_wr_pair(0x1A, 0x44u, 0x44u);    /* Soft-ramp at -60 dB */
    codec_wr_pair(0x1C, 0x44u, 0x44u);
    hal_udelay(240000);                   /* 240 ms pop-free ramp */
    codec_rmw(0x07, 0x10u, 0x00u);        /* Ramp bit off */
    codec_rmw(0x05, 0xC0u, 0xC0u);        /* Set upper rate bits */

    /* Post-Init playback route: ADCs off, DAC -> HP & Line, Class H signal-adaptive, analog muted */
    codec_rmw(0x02, 0xEEu, 0xCEu);        /* Power down ADCs, keep DAC powered */
    codec_wr(0x06, 0x30u);                /* Class H ADPTPWR_SIGNAL (zero rail-switch buzz) */
    codec_wr(0x0B, 0x3Du);                /* OSOS default PGA A */
    codec_wr(0x0C, 0x3Du);                /* OSOS default PGA B */
    codec_rmw(0x08, 0x0Fu, 0x00u);        /* CRITICAL: ALHMUX routes DAC -> HP & Line-Out! */
    codec_wr(0x10, 0x80u);                /* Mute analog mixer A */
    codec_wr(0x11, 0x80u);                /* Mute analog mixer B */
    codec_wr(0x0F, 0x80u);                /* PCM playback unmuted, DSP bypassed */
    codec_wr(0x12, 0x00u);                /* PCM mixer A = 0 dB unmuted */
    codec_wr(0x13, 0x00u);                /* PCM mixer B = 0 dB unmuted */
    codec_wr(0x18, 0x00u);                /* Master vol A = 0 dB */
    codec_wr(0x19, 0x00u);                /* Master vol B = 0 dB */
    codec_wr_pair(0x1A, 0xC4u, 0xC4u);    /* Stay muted until playback starts (zero idle hiss!) */
    codec_wr_pair(0x1C, 0xC4u, 0xC4u);

    /* 8. DMAC0 global enable + VIC 16 IRQ */
    DMAC0CONFIG = 1u;
    hal_irq_register(IRQ_DMAC0, dmac0_irq_handler);
    hal_irq_set_enable(IRQ_DMAC0, 1);

    /* 9. Bind FAT32 I/O to multi-format audio codec engine */
    {
        AudioFileOps ops = { hal_fs_open, hal_fs_read, hal_fs_lseek, hal_fs_close };
        audio_codecs_set_io(&ops);
    }

    g_audio_ready = 1;
    audio_apply_volume_and_route();
    return 0;
}

int hal_audio_ready(void) { return g_audio_ready; }

void hal_audio_set_idle_power(int idle)
{
    if (!g_audio_ready) return;
    if (idle && !mp3_playing) {
        if (g_audio_idle_off) return;
        g_audio_idle_off = 1;
        /* Power down CS42L58 HP + Line output amps & LM48557 boost pin when idle */
        codec_wr_pair(0x1A, 0xC4u, 0xC4u);
        codec_wr_pair(0x1C, 0xC4u, 0xC4u);
        codec_wr(0x03, 0xFFu);
        if (g_spk_inited) {
            spk_cmd(0x02);
            GPIOCMD = GPIO_PIN(14, 3) | 0xEu; /* drop speaker boost pin to save standby mA */
            g_spk_inited = 0;                 /* cleanly re-init on next playback */
        }
    } else if (!idle && g_audio_idle_off) {
        g_audio_idle_off = 0;
        audio_apply_volume_and_route();
    }
}

void hal_audio_set_volume(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    g_volume = percent;
    audio_apply_volume_and_route();
}

void hal_audio_set_output(int mode)
{
    if (mode < 0 || mode > 3) mode = AUDIO_OUT_AUTO;
    g_output_mode = mode;
    audio_apply_volume_and_route();
}

int hal_audio_hp_inserted(void)
{
    /* Probe Mikey (CD3282, 0x72) with real I2C ACK! Per hw_docs/i2c.md line 122,
     * Mikey may NACK completely when no plug is inserted -> return 0 (use speaker!). */
    int bus = g_mikey_bus;
    if (bus < 0) {
        if (hal_i2c_probe(1, MIKEY_ADDR))      bus = 1;
        else if (hal_i2c_probe(0, MIKEY_ADDR)) bus = 0;
        else {
            g_mikey_r0c = 0;
            return 0; /* No ACK -> headphones unplugged -> built-in speaker! */
        }
        g_mikey_bus = bus;
    } else if (!hal_i2c_probe(bus, MIKEY_ADDR)) {
        g_mikey_inited = 0;
        g_mikey_r0c = 0;
        return 0;
    }

    if (!g_mikey_inited) {
        uint8_t id = 0;
        if (hal_i2c_read_byte(bus, MIKEY_ADDR, 0x07u, &id) < 0) return 0;
        g_mikey_id = id;
        if (id != 0x51u && id != 0x52u) return 0;
        /* Exact Apple TestGpio.pe+0x1098..0x1d70 hardware-verified jack detect setup:
         * mask accessory events (08/09), set reg 03 = (r3 & ~0x1C) | 0x02, wait 7 ms! */
        uint8_t r3 = 0, r8 = 0, r9 = 0;
        hal_i2c_read_byte(bus, MIKEY_ADDR, 0x08u, &r8);
        hal_i2c_write_byte(bus, MIKEY_ADDR, 0x08u, (uint8_t)(r8 | 0xDFu));
        hal_i2c_read_byte(bus, MIKEY_ADDR, 0x09u, &r9);
        hal_i2c_write_byte(bus, MIKEY_ADDR, 0x09u, (uint8_t)((r9 | 0xDCu) & ~0x03u));
        hal_i2c_read_byte(bus, MIKEY_ADDR, 0x03u, &r3);
        hal_i2c_write_byte(bus, MIKEY_ADDR, 0x03u, (uint8_t)((r3 & ~0x1Cu) | 0x02u));
        hal_i2c_write_byte(bus, MIKEY_ADDR, 0x00u, 0x01u);
        hal_udelay(7000);
        g_mikey_inited = 1;
    }

    uint8_t st = 0;
    if (hal_i2c_read_byte(bus, MIKEY_ADDR, 0x0Cu, &st) < 0 || st == 0xFFu) {
        g_mikey_r0c = st;
        return 0;
    }
    g_mikey_r0c = st;
    /* Hardware-verified Apple TestGpio.pe+0x1d62 polarity:
     *   bit 3 == 0 -> "Headphone Status: 0,detect" (plugged in!)
     *   bit 3 == 1 -> "1,no detect" (unplugged -> enable built-in speaker!) */
    return ((st & 0x08u) == 0u) ? 1 : 0;
}

void hal_audio_fill_diag(HwDiagInfo *d)
{
    if (!d) return;
    d->spk_bus   = (uint8_t)g_spk_bus;
    d->spk_ack   = (uint8_t)g_spk_ack;
    d->mikey_bus = (g_mikey_bus >= 0) ? (uint8_t)g_mikey_bus : 0xFFu;
    d->mikey_id  = g_mikey_id;
    d->mikey_r0c = g_mikey_r0c;
}

/* Simple real-time 1st-order shelf DSP Equalizer on decoded stereo PCM */
static void apply_dsp_eq(int16_t *pcm, int samps)
{
    if (g_eq_preset == 0) return;
    int32_t lp_l = eq_lp_l, lp_r = eq_lp_r;
    int32_t hp_l = eq_hp_l, hp_r = eq_hp_r;

    for (int i = 0; i < samps; i += 2) {
        int32_t l = pcm[i];
        int32_t r = pcm[i + 1];
        /* Low-pass ~220 Hz (alpha = 1/32), Mid-high ~3.5 kHz (alpha = 1/4) */
        lp_l += (l - lp_l) >> 5;
        lp_r += (r - lp_r) >> 5;
        hp_l += (l - hp_l) >> 2;
        hp_r += (r - hp_r) >> 2;
        int32_t hi_l = l - hp_l;
        int32_t hi_r = r - hp_r;
        int32_t mid_l = hp_l - lp_l;
        int32_t mid_r = hp_r - lp_r;

        int32_t ol = l, or_ = r;
        if (g_eq_preset == 1) {
            /* Bas Güçlendirme: +5 dB low shelf, slight clean headroom */
            ol  = ((l * 7) >> 3) + ((lp_l * 5) >> 3) + (hi_l >> 3);
            or_ = ((r * 7) >> 3) + ((lp_r * 5) >> 3) + (hi_r >> 3);
        } else if (g_eq_preset == 2) {
            /* Vokal: +3.5 dB presence mids, tight bass */
            ol  = ((l * 7) >> 3) + ((mid_l * 3) >> 3);
            or_ = ((r * 7) >> 3) + ((mid_r * 3) >> 3);
        } else if (g_eq_preset == 3) {
            /* Canlı (V-Shape): crisp bass + sparkling treble */
            ol  = ((l * 7) >> 3) + (lp_l >> 1) + (hi_l >> 1);
            or_ = ((r * 7) >> 3) + (lp_r >> 1) + (hi_r >> 1);
        }
        if (ol > 32767) ol = 32767; else if (ol < -32768) ol = -32768;
        if (or_ > 32767) or_ = 32767; else if (or_ < -32768) or_ = -32768;
        pcm[i]     = (int16_t)ol;
        pcm[i + 1] = (int16_t)or_;
    }
    eq_lp_l = lp_l; eq_lp_r = lp_r;
    eq_hp_l = hp_l; eq_hp_r = hp_r;
}

void hal_audio_set_eq(int preset)
{
    if (preset < 0 || preset > 3) preset = 0;
    g_eq_preset = preset;
}

void hal_audio_seek_delta(int sec)
{
    if (!mp3_playing) return;
    audio_codec_seek_delta(sec);
}

/* Compute simple 12-bar visual energy from decoded stereo PCM frame */
static void update_spectrum(const int16_t *pcm, int samps)
{
    if (samps < 240) return;
    int step = samps / 12;
    for (int b = 0; b < 12; b++) {
        uint32_t acc = 0;
        const int16_t *p = pcm + b * step;
        for (int i = 0; i < step; i += 4) {
            int v = p[i];
            if (v < 0) v = -v;
            acc += (uint32_t)v;
        }
        int lvl = (int)(acc / (uint32_t)(step / 4)) >> 7;
        if (lvl > 100) lvl = 100;
        /* Smooth decay */
        int prev = g_spectrum[b];
        g_spectrum[b] = (uint8_t)(lvl > prev ? lvl : (prev * 3 + lvl) / 4);
    }
}

static int decode_one_chunk_raw(int16_t *dst, int *out_srate);

int hal_audio_play_file(const char *path, uint32_t file_size)
{
    hal_audio_stop();
    if (!g_audio_ready) {
        if (hal_audio_init() < 0) return -1;
    }

    int srate = 44100;
    if (audio_codec_open(path, file_size, &srate) != 0)
        return -2;

    mp3_ended        = 0;
    mp3_paused       = 0;
    mp3_playing      = 1;
    g_audio_idle_off = 0;
    eq_lp_l = eq_lp_r = eq_hp_l = eq_hp_r = 0;
    memset(g_spectrum, 0, sizeof(g_spectrum));
    memset(pcm_ring, 0, sizeof(pcm_ring));

    /* Decode the first 10 chunks (~260 ms of real PCM) BEFORE starting I2S2/DMA!
     * This both learns the 100% exact sample rate (e.g. 48000 Hz!) BEFORE touching MCLK
     * AND guarantees zero initial underrun while album art loads! */
    uint32_t prefill = 0;
    for (int i = 0; i < RING_CHUNKS - 2; i++) {
        int cur_sr = srate;
        if (!decode_one_chunk_raw(pcm_ring[i], &cur_sr))
            break;
        if (cur_sr > 0) srate = cur_sr;
        prefill++;
    }
    if (prefill == 0) {
        hal_audio_stop();
        return -3;
    }

    /* Reset I2S2 TX FIFO cleanly & lock CS42L58 sample rate WHILE DMA IS STOPPED! */
    audio_set_samplerate(srate);

    /* Start DMA on the prefilled real PCM, then unmute outputs pop-free! */
    dma_start_with_prefill(prefill);
    audio_apply_volume_and_route();
    return 0;
}

void hal_audio_pause(int paused)
{
    mp3_paused = paused ? 1 : 0;
    if (mp3_paused) {
        audio_apply_volume_and_route();
        memset(pcm_ring, 0, sizeof(pcm_ring));
        hal_dcache_clean(pcm_ring, sizeof(pcm_ring));
        memset(g_spectrum, 0, sizeof(g_spectrum));
    } else if (g_dma_running) {
        g_audio_idle_off = 0;
        /* Always stay >= 2 chunks ahead of live hardware DMA slot so we never tear it! */
        dma_filled_chunks = dma_played_chunks + 2u;
        hal_audio_service();
        audio_apply_volume_and_route();
    } else {
        audio_apply_volume_and_route();
    }
}

void hal_audio_stop(void)
{
    mp3_playing = 0;
    mp3_paused  = 0;
    mp3_ended   = 0;
    audio_apply_volume_and_route(); /* Mute outputs BEFORE stopping I2S2 clock! */
    dma_stop();
    audio_codec_close();
    memset(g_spectrum, 0, sizeof(g_spectrum));
}

int hal_audio_is_playing(void)  { return mp3_playing && !mp3_paused; }
int hal_audio_is_paused(void)   { return mp3_playing && mp3_paused; }
int hal_audio_track_ended(void) { return mp3_ended; }

/* Fill one 2304-halfword DMA chunk with decoded stereo PCM from active codec */
static int decode_one_chunk_raw(int16_t *dst, int *out_srate)
{
    if (!mp3_playing || mp3_paused) {
        memset(dst, 0, CHUNK_SAMPS * sizeof(int16_t));
        return 0;
    }

    int srate = out_srate ? *out_srate : g_cur_srate;
    int ok = audio_codec_decode_chunk(dst, &srate);
    if (!ok) {
        mp3_playing = 0;
        mp3_ended   = 1;
        memset(dst, 0, CHUNK_SAMPS * sizeof(int16_t));
        return 0;
    }
    if (out_srate && srate > 0) *out_srate = srate;

    apply_dsp_eq(dst, CHUNK_SAMPS);
    update_spectrum(dst, CHUNK_SAMPS);
    return 1;
}

void hal_audio_service(void)
{
    /* Hot-plug auto switch between headphones and built-in speaker (~2 Hz) */
    if (g_audio_ready && g_output_mode == AUDIO_OUT_AUTO) {
        uint32_t now = USEC_TIMER;
        if ((uint32_t)(now - g_hp_poll_us) >= 500000u) {
            g_hp_poll_us = now;
            int hp = hal_audio_hp_inserted();
            if (hp != g_last_hp_state)
                audio_apply_volume_and_route();
        }
    }
    if (!g_dma_running) return;

    /* SIGNED ring distance check — fixes unsigned underflow stall & prevents CPU
     * from EVER overwriting the live slot currently being read by PL080 DMA! */
    uint32_t played = dma_played_chunks;
    int32_t ahead = (int32_t)(dma_filled_chunks - played);
    if (ahead <= 1) {
        dma_filled_chunks = played + 2u;
        ahead = 2;
    }

    /* Keep up to RING_CHUNKS - 2 chunks (~260 ms) decoded ahead of hardware DMA */
    int budget = 6;
    while (budget-- > 0 && ahead < (RING_CHUNKS - 2)) {
        uint32_t slot = dma_filled_chunks % RING_CHUNKS;
        int sr = g_cur_srate;
        decode_one_chunk_raw(pcm_ring[slot], &sr);
        hal_dcache_clean(pcm_ring[slot], CHUNK_SAMPS * sizeof(int16_t));
        dma_filled_chunks++;

        /* If codec ever changed rate mid-track, cleanly reset I2S2 & resync from slot 0 */
        if (sr > 0 && sr != g_cur_srate) {
            dma_stop();
            if (slot != 0) memcpy(pcm_ring[0], pcm_ring[slot], CHUNK_SAMPS * sizeof(int16_t));
            uint32_t pf = 1;
            for (int k = 1; k < 6; k++) {
                int s2 = sr;
                if (!decode_one_chunk_raw(pcm_ring[k], &s2)) break;
                pf++;
            }
            audio_set_samplerate(sr);
            dma_start_with_prefill(pf);
            break;
        }
        played = dma_played_chunks;
        ahead = (int32_t)(dma_filled_chunks - played);
        if (ahead <= 1) {
            dma_filled_chunks = played + 2u;
            ahead = 2;
        }
    }
}

void hal_audio_get_progress(uint32_t *elapsed_sec, uint32_t *total_sec, int *permille)
{
    if (!mp3_playing) {
        *elapsed_sec = 0; *total_sec = 0; *permille = 0;
        return;
    }
    audio_codec_get_progress(elapsed_sec, total_sec, permille);
}

void hal_audio_get_spectrum(uint8_t bars[12])
{
    memcpy(bars, g_spectrum, 12);
}

const char *hal_audio_format_tag(void)
{
    return audio_codec_format_tag();
}
