#include "hal.h"
#include "s5l8730_regs.h"
#include "mp3dec.h"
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
#define RING_CHUNKS  8
#define CHUNK_SAMPS  2304   /* 1152 stereo frames = 2304 int16 halfwords (1 MP3 frame!) */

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

/* Streaming MP3 decoder state */
#define MP3_INBUF_SIZE 32768
static uint8_t     mp3_inbuf[MP3_INBUF_SIZE] __attribute__((aligned(32)));
static int16_t     mp3_frame_pcm[2304]       __attribute__((aligned(32)));
static HMP3Decoder mp3_dec        = NULL;
static int         mp3_fd         = -1;
static int         mp3_bytes_left = 0;
static uint8_t    *mp3_read_ptr   = mp3_inbuf;
static int         mp3_eof        = 0;
static int         mp3_playing    = 0;
static int         mp3_paused     = 0;
static int         mp3_ended      = 0;
static uint32_t    mp3_file_size  = 0;
static uint32_t    mp3_file_pos   = 0;
static uint32_t    mp3_data_start = 0;
static uint32_t    mp3_frames_dec = 0;
static uint32_t    mp3_bitrate    = 128000;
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

/* ---- Sample Rate Table (hw_docs/audio-i2s.md) ---- */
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
    I2S2_DIV = div;

    /* Disable MCLK, configure source 0 / div 4, re-enable MCLK, update codec reg 05 */
    CLKCON4 |= (1u << 15);
    CLKCON4 = (CLKCON4 & ~0x7FFFu) | 3u;
    CLKCON4 &= ~(1u << 15);
    hal_udelay(100);
    codec_rmw(0x05, 0x1Fu, code);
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

    /* Headphone volume (audio-codec.md: clamp(-67 + (v*70>>8), -60, 12) & 0x7F; bit7=mute) */
    if (!want_hp || g_volume <= 0 || mp3_paused) {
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
        /* Ensure CS42L58 Line-Out mixer & digital PCM path (0x12/0x13/0x18/0x19) are UNMUTED! */
        codec_wr(0x12, 0x00u);
        codec_wr(0x13, 0x00u);
        codec_wr(0x18, 0x00u);
        codec_wr(0x19, 0x00u);
        /* Drive CS42L58 line-out cleanly (+6 dB = 0x06) and scale via LM48557 gain table! */
        codec_wr_pair(0x1C, 0x06u, 0x06u);

        int idx = 1 + (v255 * 19) / 255;
        if (idx < 1) idx = 1;
        if (idx > 20) idx = 20;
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

static void dma_start(void)
{
    if (g_dma_running) return;

    /* Zero ring buffer to silence before starting */
    memset(pcm_ring, 0, sizeof(pcm_ring));
    hal_dcache_clean(pcm_ring, sizeof(pcm_ring));

    /* Build 8 circular PL080 LLI items:
     * count=CHUNK_SAMPS (2304 <= 4095), SBSize=1 (4), DBSize=1 (4),
     * SWidth=1 (16-bit), DWidth=1 (16-bit), SI=1, DI=0, I=1 (TC IRQ) */
    uint32_t ctrl = (uint32_t)(CHUNK_SAMPS & 0xFFFu)
                  | (1u << 12)   /* SBSize = 4 */
                  | (1u << 15)   /* DBSize = 4 */
                  | (1u << 18)   /* SWidth = 16-bit */
                  | (1u << 21)   /* DWidth = 16-bit */
                  | (1u << 26)   /* SI = 1 */
                  | (1u << 31);  /* I = 1 (TC IRQ) */

    for (int i = 0; i < RING_CHUNKS; i++) {
        dma_llis[i].src  = (uint32_t)&pcm_ring[i][0];
        dma_llis[i].dst  = I2S2_TXFIFO_ADDR;
        dma_llis[i].next = (uint32_t)&dma_llis[(i + 1) % RING_CHUNKS];
        dma_llis[i].ctrl = ctrl;
    }
    hal_dcache_clean(dma_llis, sizeof(dma_llis));

    /* Stop any existing transfer on channel 0 */
    DMAC0_CH(DMA_CH, 0x10) = 0;
    DMAC0INTTCCLR  = (1u << DMA_CH);
    DMAC0INTERRCLR = (1u << DMA_CH);

    /* Load first LLI into channel 0 */
    DMAC0_CH(DMA_CH, 0x00) = dma_llis[0].src;
    DMAC0_CH(DMA_CH, 0x04) = dma_llis[0].dst;
    DMAC0_CH(DMA_CH, 0x08) = dma_llis[0].next;
    DMAC0_CH(DMA_CH, 0x0C) = dma_llis[0].ctrl;

    dma_played_chunks = 0;
    dma_filled_chunks = RING_CHUNKS; /* prefilled with silence */

    /* Enable channel 0: E=1, DestPeriph=0 (I2S2 TX on DMAC0 req 0), Flow=1 (M2P), ITC=1 */
    DMAC0_CH(DMA_CH, 0x10) = (1u << 0) | (0u << 6) | (1u << 11) | (1u << 15);

    /* Start I2S2 TX (audio-i2s.md: OR 6 into TXCOM) */
    I2S2_TXCOM |= 6u;
    g_dma_running = 1;
}

static void dma_stop(void)
{
    if (!g_dma_running) return;
    I2S2_TXCOM &= ~4u;
    DMAC0_CH(DMA_CH, 0x10) = 0;
    DMAC0INTTCCLR = (1u << DMA_CH);
    g_dma_running = 0;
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

    /* 4. Configure MCLK (CLKCON4 = 0x3C500010, source 0 / div 4) & Codec reset pulse GPIO 14.4 */
    CLKCON4 |= (1u << 15);
    CLKCON4 = (CLKCON4 & ~0x7FFFu) | 3u;
    GPIOCMD = GPIO_PIN(14, 4) | 0xEu; /* Reset low */
    hal_udelay(1000);
    CLKCON4 &= ~(1u << 15);           /* MCLK on */
    hal_udelay(100);
    GPIOCMD = GPIO_PIN(14, 4) | 0xFu; /* Reset high */
    hal_udelay(2000);

    /* 5. CS42L58 Mode 1 init (audio-codec.md lines 61-65)
     *    Enable BOTH HP (0xA0) and Line-Out/Speaker (0x0A) -> 0xAA during Mode 4 ramp! */
    g_codec_reg03 = 0xAAu;
    codec_wr(0x03, 0xAAu);
    codec_rmw(0x04, 0x20u, 0x20u); /* Codec serial clock master */
    codec_rmw(0x04, 0x0Eu, 0x00u);
    codec_rmw(0x04, 0xC0u, 0x00u);
    codec_rmw(0x07, 0x1Cu, 0x0Cu);
    codec_wr(0x0D, 0x00u);         /* PCM ch A = 0 dB unmuted */
    codec_wr(0x0E, 0x00u);         /* PCM ch B = 0 dB unmuted */
    codec_rmw(0x0F, 0x80u, 0x80u); /* Analog bypass mute; digital PCM active */
    codec_wr(0x10, 0x80u);
    codec_wr(0x11, 0x80u);
    codec_wr(0x12, 0x00u);         /* Unmute Line/PCM mixer A (DxeCS42L58.pe+0xde8) */
    codec_wr(0x13, 0x00u);         /* Unmute Line/PCM mixer B */
    codec_wr(0x18, 0x00u);         /* PCM Line level A = 0 dB */
    codec_wr(0x19, 0x00u);         /* PCM Line level B = 0 dB */

    /* 6. I2S2 controller setup (audio-i2s.md) */
    I2S2_CLKCON = 1u;
    I2S2_TXCON  = 0x03100099u; /* Codec mode 1 */
    I2S2_RXCON  = 0x00001000u;
    audio_set_samplerate(44100);

    /* 7. CS42L58 Mode 4 power-up ramp (audio-codec.md lines 67-69) */
    codec_rmw(0x04, 0x01u, 0x00u);        /* Clear MCLK disable */
    codec_wr_pair(0x1A, 0xC4u, 0xC4u);    /* HP muted -60 dB */
    codec_wr_pair(0x1C, 0xC4u, 0xC4u);    /* Line muted -60 dB */
    codec_rmw(0x07, 0x10u, 0x10u);        /* Ramp bit on */
    codec_wr(0x02, 0xEEu);                /* Bit 0 clear = power up DAC/playback, inputs off */
    codec_wr_pair(0x1A, 0x44u, 0x44u);    /* Unmute at -60 dB */
    codec_wr_pair(0x1C, 0x44u, 0x44u);
    hal_udelay(240000);                   /* 240 ms pop-free ramp */
    codec_rmw(0x07, 0x10u, 0x00u);        /* Ramp bit off */
    codec_rmw(0x05, 0xC0u, 0xC0u);        /* Set upper rate bits */

    /* 8. DMAC0 global enable + VIC 16 IRQ */
    DMAC0CONFIG = 1u;
    hal_irq_register(IRQ_DMAC0, dmac0_irq_handler);
    hal_irq_set_enable(IRQ_DMAC0, 1);

    /* 9. Init Helix MP3 decoder */
    mp3_dec = MP3InitDecoder();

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

/* ---- MP3 Input Refill ---- */
static void mp3_refill(void)
{
    if (mp3_eof || mp3_fd < 0) return;
    if (mp3_bytes_left > 0 && mp3_read_ptr != mp3_inbuf)
        memmove(mp3_inbuf, mp3_read_ptr, (size_t)mp3_bytes_left);
    mp3_read_ptr = mp3_inbuf;

    int space = MP3_INBUF_SIZE - mp3_bytes_left;
    if (space < 4096) return;

    int rd = hal_fs_read(mp3_fd, mp3_inbuf + mp3_bytes_left, (size_t)space);
    if (rd <= 0) {
        mp3_eof = 1;
    } else {
        mp3_bytes_left += rd;
        mp3_file_pos   += (uint32_t)rd;
    }
}

static void mp3_skip_id3v2(void)
{
    mp3_refill();
    if (mp3_bytes_left >= 10 &&
        mp3_read_ptr[0] == 'I' && mp3_read_ptr[1] == 'D' && mp3_read_ptr[2] == '3') {
        uint32_t sz = (((uint32_t)(mp3_read_ptr[6] & 0x7Fu)) << 21) |
                      (((uint32_t)(mp3_read_ptr[7] & 0x7Fu)) << 14) |
                      (((uint32_t)(mp3_read_ptr[8] & 0x7Fu)) << 7)  |
                       ((uint32_t)(mp3_read_ptr[9] & 0x7Fu));
        uint32_t skip = 10u + sz;
        if (mp3_read_ptr[5] & 0x10u) skip += 10u; /* footer */
        mp3_data_start = skip;
        if (skip < mp3_file_size) {
            hal_fs_lseek(mp3_fd, (int)skip, SEEK_SET);
            mp3_file_pos   = skip;
            mp3_bytes_left = 0;
            mp3_read_ptr   = mp3_inbuf;
            mp3_refill();
        }
    }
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
    if (!mp3_playing || mp3_fd < 0) return;
    uint32_t bps = (mp3_bitrate >= 32000u) ? (mp3_bitrate / 8u) : 16000u;
    int32_t delta_bytes = sec * (int32_t)bps;
    int32_t new_pos = (int32_t)mp3_file_pos + delta_bytes;
    if (new_pos < (int32_t)mp3_data_start) new_pos = (int32_t)mp3_data_start;
    if ((uint32_t)new_pos >= mp3_file_size - 4096u) {
        if (mp3_file_size > 4096u) new_pos = (int32_t)(mp3_file_size - 4096u);
        else new_pos = (int32_t)mp3_data_start;
    }
    hal_fs_lseek(mp3_fd, new_pos, SEEK_SET);
    mp3_file_pos   = (uint32_t)new_pos;
    mp3_bytes_left = 0;
    mp3_read_ptr   = mp3_inbuf;
    mp3_eof        = 0;
    uint32_t sr = g_cur_srate ? (uint32_t)g_cur_srate : 44100u;
    uint32_t rel_b = (mp3_file_pos > mp3_data_start) ? (mp3_file_pos - mp3_data_start) : 0;
    mp3_frames_dec = (uint32_t)(((uint64_t)(rel_b / bps) * sr) / 1152u);
    mp3_refill();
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

int hal_audio_play_file(const char *path, uint32_t file_size)
{
    hal_audio_stop();
    if (!g_audio_ready) {
        if (hal_audio_init() < 0) return -1;
    }

    mp3_fd = hal_fs_open(path);
    if (mp3_fd < 0) return -2;

    mp3_dec        = MP3InitDecoder();
    mp3_bytes_left = 0;
    mp3_read_ptr   = mp3_inbuf;
    mp3_eof        = 0;
    mp3_ended      = 0;
    mp3_paused     = 0;
    mp3_file_size  = file_size ? file_size : 1u;
    mp3_file_pos   = 0;
    mp3_data_start = 0;
    mp3_frames_dec = 0;
    mp3_bitrate    = 192000;
    memset(g_spectrum, 0, sizeof(g_spectrum));

    mp3_skip_id3v2();
    mp3_playing = 1;
    g_audio_idle_off = 0;

    /* Pre-start DMA with silence, then immediately fill ring via service */
    dma_start();
    audio_apply_volume_and_route();
    hal_audio_service();
    return 0;
}

void hal_audio_pause(int paused)
{
    mp3_paused = paused ? 1 : 0;
    if (mp3_paused) {
        memset(pcm_ring, 0, sizeof(pcm_ring));
        hal_dcache_clean(pcm_ring, sizeof(pcm_ring));
        memset(g_spectrum, 0, sizeof(g_spectrum));
    } else if (g_dma_running) {
        g_audio_idle_off = 0;
        /* Snap write cursor to DMA cursor so resume starts immediately without lag */
        dma_filled_chunks = dma_played_chunks;
    }
    audio_apply_volume_and_route();
}

void hal_audio_stop(void)
{
    mp3_playing = 0;
    mp3_paused  = 0;
    mp3_ended   = 0;
    dma_stop();
    if (mp3_fd >= 0) {
        hal_fs_close(mp3_fd);
        mp3_fd = -1;
    }
    memset(g_spectrum, 0, sizeof(g_spectrum));
    audio_apply_volume_and_route();
}

int hal_audio_is_playing(void)  { return mp3_playing && !mp3_paused; }
int hal_audio_is_paused(void)   { return mp3_playing && mp3_paused; }
int hal_audio_track_ended(void) { return mp3_ended; }

/* Fill one 2304-halfword DMA chunk with decoded stereo PCM */
static int decode_one_chunk(int16_t *dst)
{
    if (!mp3_playing || mp3_paused || !mp3_dec) {
        memset(dst, 0, CHUNK_SAMPS * sizeof(int16_t));
        return 0;
    }

    for (int tries = 0; tries < 12; tries++) {
        if (mp3_bytes_left < 2048 && !mp3_eof)
            mp3_refill();

        if (mp3_bytes_left < 4) {
            mp3_playing = 0;
            mp3_ended   = 1;
            memset(dst, 0, CHUNK_SAMPS * sizeof(int16_t));
            return 0;
        }

        int off = MP3FindSyncWord(mp3_read_ptr, mp3_bytes_left);
        if (off < 0) {
            mp3_bytes_left = 0;
            mp3_read_ptr   = mp3_inbuf;
            if (mp3_eof) {
                mp3_playing = 0;
                mp3_ended   = 1;
                memset(dst, 0, CHUNK_SAMPS * sizeof(int16_t));
                return 0;
            }
            continue;
        }
        mp3_read_ptr   += off;
        mp3_bytes_left -= off;

        int err = MP3Decode(mp3_dec, &mp3_read_ptr, &mp3_bytes_left, mp3_frame_pcm, 0);
        if (err == ERR_MP3_NONE) {
            MP3FrameInfo fi;
            MP3GetLastFrameInfo(mp3_dec, &fi);
            if (fi.samprate > 0 && fi.samprate != g_cur_srate)
                audio_set_samplerate(fi.samprate);
            if (fi.bitrate > 0)
                mp3_bitrate = (uint32_t)fi.bitrate;
            mp3_frames_dec++;

            if (fi.nChans == 2 && fi.outputSamps == CHUNK_SAMPS) {
                memcpy(dst, mp3_frame_pcm, CHUNK_SAMPS * sizeof(int16_t));
            } else if (fi.nChans == 1) {
                /* Mono -> duplicate to stereo */
                int n = fi.outputSamps;
                if (n > CHUNK_SAMPS / 2) n = CHUNK_SAMPS / 2;
                for (int i = 0; i < n; i++) {
                    dst[i * 2]     = mp3_frame_pcm[i];
                    dst[i * 2 + 1] = mp3_frame_pcm[i];
                }
                for (int i = n * 2; i < CHUNK_SAMPS; i++) dst[i] = 0;
            } else {
                int n = fi.outputSamps;
                if (n > CHUNK_SAMPS) n = CHUNK_SAMPS;
                memcpy(dst, mp3_frame_pcm, (size_t)n * sizeof(int16_t));
                if (n < CHUNK_SAMPS)
                    memset(dst + n, 0, (size_t)(CHUNK_SAMPS - n) * sizeof(int16_t));
            }
            apply_dsp_eq(dst, CHUNK_SAMPS);
            update_spectrum(dst, CHUNK_SAMPS);
            return 1;
        } else if (err == ERR_MP3_INDATA_UNDERFLOW || err == ERR_MP3_MAINDATA_UNDERFLOW) {
            if (mp3_eof) {
                mp3_playing = 0;
                mp3_ended   = 1;
                memset(dst, 0, CHUNK_SAMPS * sizeof(int16_t));
                return 0;
            }
            mp3_refill();
        } else {
            /* Bad sync / frame: advance 1 byte and resync */
            if (mp3_bytes_left > 0) { mp3_read_ptr++; mp3_bytes_left--; }
        }
    }

    memset(dst, 0, CHUNK_SAMPS * sizeof(int16_t));
    return 0;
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

    /* Catch up if DMA ran ahead (never block) */
    uint32_t played = dma_played_chunks;
    if ((int32_t)(played - dma_filled_chunks) > RING_CHUNKS)
        dma_filled_chunks = played;

    /* Keep up to RING_CHUNKS - 1 chunks decoded ahead of hardware DMA pointer */
    int budget = 4;
    while (budget-- > 0 && (dma_filled_chunks - played) < (RING_CHUNKS - 1)) {
        uint32_t slot = dma_filled_chunks % RING_CHUNKS;
        decode_one_chunk(pcm_ring[slot]);
        hal_dcache_clean(pcm_ring[slot], CHUNK_SAMPS * sizeof(int16_t));
        dma_filled_chunks++;
        played = dma_played_chunks;
    }
}

void hal_audio_get_progress(uint32_t *elapsed_sec, uint32_t *total_sec, int *permille)
{
    if (!mp3_playing) {
        *elapsed_sec = 0; *total_sec = 0; *permille = 0;
        return;
    }
    uint32_t sr = g_cur_srate ? (uint32_t)g_cur_srate : 44100u;
    uint32_t el = (uint32_t)(((uint64_t)mp3_frames_dec * 1152u) / sr);
    uint32_t audio_bytes = (mp3_file_size > mp3_data_start) ? (mp3_file_size - mp3_data_start) : mp3_file_size;
    uint32_t bps = (mp3_bitrate >= 32000u) ? (mp3_bitrate / 8u) : 16000u;
    uint32_t tot = audio_bytes / bps;
    if (tot < el + 1) tot = el + 1;

    uint32_t pos = (mp3_file_pos > mp3_data_start) ? (mp3_file_pos - mp3_data_start) : 0;
    int pm = (audio_bytes > 0) ? (int)(((uint64_t)pos * 1000u) / audio_bytes) : 0;
    if (pm > 1000) pm = 1000;

    *elapsed_sec = el;
    *total_sec   = tot;
    *permille    = pm;
}

void hal_audio_get_spectrum(uint8_t bars[12])
{
    memcpy(bars, g_spectrum, 12);
}
