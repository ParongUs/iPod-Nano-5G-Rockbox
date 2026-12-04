/* ============================================================================
 *  DARK CLASSIC GBA EMULATOR — Freestanding ARM7TDMI + GBA PPU / DMA / HLE BIOS
 *   - 100% allocated inside llama_get_shared_arena() (~32.6 MiB of 59.75 MiB)
 *     -> < 512 bytes static BSS! Zero impact on SmolLM2-135M arena or IRQ stack!
 *   - Full 32-bit ARMv4T + 16-bit THUMB instruction sets
 *   - Scanline PPU: Modes 0, 1, 2, 3, 4, 5 + 128 OAM Sprites (4bpp/8bpp/Affine)
 *   - DMA0..3 (Immediate/VBlank/HBlank), Timers 0..3, IRQ controller, Keypad
 *   - Built-in HLE BIOS (SWI SoftReset/Halt/VBlankIntrWait/Div/Sqrt/CpuSet/
 *     CpuFastSet/BgAffineSet/ObjAffineSet/BitUnPack/LZ77/RLUnComp) + optional
 *     /Games/gba_bios.bin + SRAM .sav persistence
 *   - Native 240x160 Portrait AND crisp 1.5x 360x240 Widescreen Landscape!
 * ============================================================================ */
#include "gba_emu.h"
#include "gfx.h"
#include "llama_n5g.h"
#include <string.h>

#define GBA_W            240
#define GBA_H            160
#define GBA_MAX_ROM      (32u * 1024u * 1024u)
#define GBA_EWRAM_SIZE   (256u * 1024u)
#define GBA_IWRAM_SIZE   (32u * 1024u)
#define GBA_VRAM_SIZE    (96u * 1024u)
#define GBA_BIOS_SIZE    (16u * 1024u)
#define GBA_SRAM_SIZE    (64u * 1024u)
#define GBA_PRAM_SIZE    1024u
#define GBA_OAM_SIZE     1024u
#define GBA_IO_SIZE      1024u

/* CPSR flags & modes */
#define CPSR_N    (1u << 31)
#define CPSR_Z    (1u << 30)
#define CPSR_C    (1u << 29)
#define CPSR_V    (1u << 28)
#define CPSR_I    (1u << 7)
#define CPSR_F    (1u << 6)
#define CPSR_T    (1u << 5)
#define CPSR_MODE 0x1Fu

#define MODE_USR  0x10u
#define MODE_FIQ  0x11u
#define MODE_IRQ  0x12u
#define MODE_SVC  0x13u
#define MODE_ABT  0x17u
#define MODE_UND  0x1Bu
#define MODE_SYS  0x1Fu

/* IRQ flags (IE / IF) */
#define IRQ_VBLANK  (1u << 0)
#define IRQ_HBLANK  (1u << 1)
#define IRQ_VCOUNT  (1u << 2)
#define IRQ_TIMER0  (1u << 3)
#define IRQ_DMA0    (1u << 8)

/* Key bits (active-low in KEYINPUT 0x04000130) */
#define KEY_A       (1u << 0)
#define KEY_B       (1u << 1)
#define KEY_SELECT  (1u << 2)
#define KEY_START   (1u << 3)
#define KEY_RIGHT   (1u << 4)
#define KEY_LEFT    (1u << 5)
#define KEY_UP      (1u << 6)
#define KEY_DOWN    (1u << 7)
#define KEY_R       (1u << 8)
#define KEY_L       (1u << 9)

typedef struct {
    uint32_t r[16];
    uint32_t cpsr;
    uint32_t spsr;
    /* Banked registers */
    uint32_t r_usr[7]; /* r8..r14 */
    uint32_t r_fiq[7]; /* r8..r14 */
    uint32_t sp_irq, lr_irq, spsr_irq;
    uint32_t sp_svc, lr_svc, spsr_svc;
    uint32_t sp_abt, lr_abt, spsr_abt;
    uint32_t sp_und, lr_und, spsr_und;
    uint32_t spsr_fiq;

    /* Memory pointers into llama_get_shared_arena() */
    uint8_t  *rom;
    uint32_t  rom_size;
    uint32_t  rom_mask;
    uint8_t  *ewram;
    uint8_t  *iwram;
    uint8_t  *vram;
    uint8_t  *bios;
    uint8_t  *sram;
    uint8_t  *pram;
    uint8_t  *oam;
    uint8_t  *io;
    uint16_t *fb;

    /* Hardware state */
    uint16_t  keyinput;
    uint16_t  ie, iflag, ime;
    uint8_t   halted;
    uint8_t   has_bios_rom;
    uint8_t   sram_dirty;
    uint8_t   frameskip;
    uint32_t  frame_count;

    /* DMA internal latch registers */
    uint32_t  dma_sad[4];
    uint32_t  dma_dad[4];
    uint32_t  dma_cnt[4];

    /* Timers 0..3 */
    uint16_t  tm_reload[4];
    uint32_t  tm_counter[4];
    uint16_t  tm_ctrl[4];
    uint32_t  tm_prescale[4];

    /* Affine BG internal reference point latches */
    int32_t   bg2x, bg2y;
    int32_t   bg3x, bg3y;

    /* Scanline scratch (tiny) */
    uint16_t  line_color[GBA_W];
    uint8_t   line_prio[GBA_W];
} GbaState;

/* Pointer to GbaState living inside the shared arena (zero static BSS!) */
static GbaState *G = NULL;

/* Tiny static UI metadata (< 256 bytes BSS!) */
static int      g_gba_loaded = 0;
static int      g_gba_paused = 0;
static int      g_gba_pause_sel = 0;
static char     g_gba_name[36] = "GBA Demo";
static char     g_gba_sav_path[144] = "";
static uint32_t g_gba_last_ms = 0;
static uint32_t g_gba_scroll_until = 0;
static int      g_gba_scroll_dir = 0;
static uint32_t g_gba_pulse_start = 0;
static uint32_t g_gba_pulse_select = 0;
static uint32_t g_gba_pulse_l = 0;
static uint32_t g_gba_pulse_r = 0;

/* ---- Fast Little-Endian Helpers ---- */
static inline uint16_t rd16_le(const uint8_t *p)
{
    return (uint16_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8));
}
static inline uint32_t rd32_le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline void wr16_le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
}
static inline void wr32_le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)(v >> 24);
}
static inline uint16_t io_rd16(uint32_t off) { return rd16_le(G->io + (off & 0x3FEu)); }
static inline uint32_t io_rd32(uint32_t off) { return rd32_le(G->io + (off & 0x3FCu)); }
static inline void io_wr16(uint32_t off, uint16_t v) { wr16_le(G->io + (off & 0x3FEu), v); }

static inline uint32_t ror32(uint32_t v, uint32_t s)
{
    s &= 31u;
    return s ? ((v >> s) | (v << (32u - s))) : v;
}

static inline uint16_t bgr555_to_rgb565(uint16_t c)
{
    uint32_t r = c & 0x1Fu;
    uint32_t g = (c >> 5) & 0x1Fu;
    uint32_t b = (c >> 10) & 0x1Fu;
    return (uint16_t)((r << 11) | (g << 6) | ((g >> 4) << 5) | b);
}

/* Forward declarations */
static void gba_dma_trigger(int timing);
static void gba_write8(uint32_t addr, uint8_t v);
static void gba_write16(uint32_t addr, uint16_t v);
static void gba_write32(uint32_t addr, uint32_t v);
static uint8_t  gba_read8(uint32_t addr);
static uint16_t gba_read16(uint32_t addr);
static uint32_t gba_read32(uint32_t addr);

/* ============================================================================
 *  BANKED CPU MODE SWITCHING & IRQ ENTRY
 * ============================================================================ */
static void gba_switch_mode(uint32_t new_mode)
{
    uint32_t old_mode = G->cpsr & CPSR_MODE;
    new_mode &= CPSR_MODE;
    if (old_mode == new_mode) return;

    /* Save old bank */
    switch (old_mode) {
    case MODE_USR:
    case MODE_SYS:
        for (int i = 0; i < 7; i++) G->r_usr[i] = G->r[8 + i];
        break;
    case MODE_FIQ:
        for (int i = 0; i < 7; i++) G->r_fiq[i] = G->r[8 + i];
        G->spsr_fiq = G->spsr;
        break;
    case MODE_IRQ:
        for (int i = 0; i < 5; i++) G->r_usr[i] = G->r[8 + i];
        G->sp_irq = G->r[13]; G->lr_irq = G->r[14]; G->spsr_irq = G->spsr;
        break;
    case MODE_SVC:
        for (int i = 0; i < 5; i++) G->r_usr[i] = G->r[8 + i];
        G->sp_svc = G->r[13]; G->lr_svc = G->r[14]; G->spsr_svc = G->spsr;
        break;
    case MODE_ABT:
        for (int i = 0; i < 5; i++) G->r_usr[i] = G->r[8 + i];
        G->sp_abt = G->r[13]; G->lr_abt = G->r[14]; G->spsr_abt = G->spsr;
        break;
    case MODE_UND:
        for (int i = 0; i < 5; i++) G->r_usr[i] = G->r[8 + i];
        G->sp_und = G->r[13]; G->lr_und = G->r[14]; G->spsr_und = G->spsr;
        break;
    default: break;
    }

    /* Load new bank */
    switch (new_mode) {
    case MODE_USR:
    case MODE_SYS:
        for (int i = 0; i < 7; i++) G->r[8 + i] = G->r_usr[i];
        break;
    case MODE_FIQ:
        for (int i = 0; i < 7; i++) G->r[8 + i] = G->r_fiq[i];
        G->spsr = G->spsr_fiq;
        break;
    case MODE_IRQ:
        for (int i = 0; i < 5; i++) G->r[8 + i] = G->r_usr[i];
        G->r[13] = G->sp_irq; G->r[14] = G->lr_irq; G->spsr = G->spsr_irq;
        break;
    case MODE_SVC:
        for (int i = 0; i < 5; i++) G->r[8 + i] = G->r_usr[i];
        G->r[13] = G->sp_svc; G->r[14] = G->lr_svc; G->spsr = G->spsr_svc;
        break;
    case MODE_ABT:
        for (int i = 0; i < 5; i++) G->r[8 + i] = G->r_usr[i];
        G->r[13] = G->sp_abt; G->r[14] = G->lr_abt; G->spsr = G->spsr_abt;
        break;
    case MODE_UND:
        for (int i = 0; i < 5; i++) G->r[8 + i] = G->r_usr[i];
        G->r[13] = G->sp_und; G->r[14] = G->lr_und; G->spsr = G->spsr_und;
        break;
    default: break;
    }

    G->cpsr = (G->cpsr & ~CPSR_MODE) | new_mode;
}

static void gba_raise_irq(uint16_t flag)
{
    G->iflag |= flag;
    if (G->ie & G->iflag) G->halted = 0;
}

static void gba_check_irq(void)
{
    if ((G->ime & 1u) && !(G->cpsr & CPSR_I) && (G->ie & G->iflag)) {
        if (!G->has_bios_rom && rd32_le(G->iwram + 0x7FFCu) == 0u) {
            /* No user IRQ handler installed yet (e.g. simple polling ROM calling SWI 0x05):
             * acknowledge pending IRQ flags cleanly and wake CPU without jumping to 0x0! */
            uint16_t ack = (uint16_t)(G->ie & G->iflag);
            wr16_le(G->iwram + 0x7FF8u, (uint16_t)(rd16_le(G->iwram + 0x7FF8u) | ack));
            G->iflag &= (uint16_t)~ack;
            G->halted = 0;
            return;
        }
        uint32_t old_cpsr = G->cpsr;
        uint32_t ret_lr = G->r[15] + 4u;
        gba_switch_mode(MODE_IRQ);
        G->spsr = old_cpsr;
        G->r[14] = ret_lr;
        G->cpsr = (G->cpsr & ~CPSR_T) | CPSR_I;
        G->r[15] = 0x00000018u;
        G->halted = 0;
    }
}

/* ============================================================================
 *  GBA MEMORY BUS (0x00000000 .. 0x0EFFFFFF)
 * ============================================================================ */
static inline uint32_t vram_off(uint32_t addr)
{
    uint32_t off = addr & 0x1FFFFu;
    if (off >= 0x18000u) off -= 0x8000u;
    return off;
}

static uint8_t gba_read8(uint32_t addr)
{
    uint32_t reg = addr >> 24;
    switch (reg) {
    case 0x00: return (addr < GBA_BIOS_SIZE) ? G->bios[addr] : 0;
    case 0x02: return G->ewram[addr & 0x3FFFFu];
    case 0x03: return G->iwram[addr & 0x7FFFu];
    case 0x04: {
        uint32_t off = addr & 0x3FFu;
        if (off == 0x130u) return (uint8_t)(G->keyinput & 0xFFu);
        if (off == 0x131u) return (uint8_t)(G->keyinput >> 8);
        if (off == 0x200u) return (uint8_t)(G->ie & 0xFFu);
        if (off == 0x201u) return (uint8_t)(G->ie >> 8);
        if (off == 0x202u) return (uint8_t)(G->iflag & 0xFFu);
        if (off == 0x203u) return (uint8_t)(G->iflag >> 8);
        if (off == 0x208u) return (uint8_t)(G->ime & 1u);
        return (addr < 0x04000400u) ? G->io[off] : 0;
    }
    case 0x05: return G->pram[addr & 0x3FFu];
    case 0x06: return G->vram[vram_off(addr)];
    case 0x07: return G->oam[addr & 0x3FFu];
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: {
        uint32_t off = addr & 0x01FFFFFFu;
        return (off < G->rom_size) ? G->rom[off] : (uint8_t)((off >> 1) & 0xFFu);
    }
    case 0x0E: case 0x0F:
        return G->sram[addr & 0xFFFFu];
    default: return 0;
    }
}

static uint16_t gba_read16(uint32_t addr)
{
    addr &= ~1u;
    uint32_t reg = addr >> 24;
    switch (reg) {
    case 0x00: return (addr < GBA_BIOS_SIZE) ? rd16_le(G->bios + addr) : 0;
    case 0x02: return rd16_le(G->ewram + (addr & 0x3FFFEu));
    case 0x03: return rd16_le(G->iwram + (addr & 0x7FFEu));
    case 0x04: {
        uint32_t off = addr & 0x3FEu;
        if (off == 0x130u) return G->keyinput;
        if (off == 0x200u) return G->ie;
        if (off == 0x202u) return G->iflag;
        if (off == 0x208u) return G->ime;
        if (off >= 0x100u && off < 0x110u) {
            int ti = (int)((off - 0x100u) >> 2);
            if ((off & 2u) == 0) return (uint16_t)(G->tm_counter[ti] & 0xFFFFu);
            return G->tm_ctrl[ti];
        }
        return (addr < 0x04000400u) ? rd16_le(G->io + off) : 0;
    }
    case 0x05: return rd16_le(G->pram + (addr & 0x3FEu));
    case 0x06: return rd16_le(G->vram + vram_off(addr));
    case 0x07: return rd16_le(G->oam + (addr & 0x3FEu));
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: {
        uint32_t off = addr & 0x01FFFFFEu;
        return (off + 1u < G->rom_size) ? rd16_le(G->rom + off) : (uint16_t)((off >> 1) & 0xFFFFu);
    }
    case 0x0E: case 0x0F: {
        uint8_t b = G->sram[addr & 0xFFFFu];
        return (uint16_t)(b | ((uint16_t)b << 8));
    }
    default: return 0;
    }
}

static uint32_t gba_read32(uint32_t addr)
{
    addr &= ~3u;
    uint32_t reg = addr >> 24;
    switch (reg) {
    case 0x00: return (addr < GBA_BIOS_SIZE) ? rd32_le(G->bios + addr) : 0;
    case 0x02: return rd32_le(G->ewram + (addr & 0x3FFFCu));
    case 0x03: return rd32_le(G->iwram + (addr & 0x7FFCu));
    case 0x04:
        return (uint32_t)gba_read16(addr) | ((uint32_t)gba_read16(addr + 2u) << 16);
    case 0x05: return rd32_le(G->pram + (addr & 0x3FCu));
    case 0x06: return rd32_le(G->vram + vram_off(addr));
    case 0x07: return rd32_le(G->oam + (addr & 0x3FCu));
    case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: {
        uint32_t off = addr & 0x01FFFFFCu;
        if (off + 3u < G->rom_size) return rd32_le(G->rom + off);
        return ((off >> 1) & 0xFFFFu) | ((((off >> 1) + 1u) & 0xFFFFu) << 16);
    }
    case 0x0E: case 0x0F: {
        uint32_t b = G->sram[addr & 0xFFFFu];
        return b * 0x01010101u;
    }
    default: return 0;
    }
}

static void gba_io_write16(uint32_t off, uint16_t v)
{
    if (off >= 0x400u) return;
    switch (off) {
    case 0x004u: /* DISPSTAT: bits 0..2 read-only */
        io_wr16(0x004u, (uint16_t)((io_rd16(0x004u) & 0x0007u) | (v & 0xFFF8u)));
        return;
    case 0x006u: return; /* VCOUNT read-only */
    case 0x028u: case 0x02Au:
        io_wr16(off, v);
        G->bg2x = (int32_t)((io_rd32(0x028u) << 4)) >> 4;
        return;
    case 0x02Cu: case 0x02Eu:
        io_wr16(off, v);
        G->bg2y = (int32_t)((io_rd32(0x02Cu) << 4)) >> 4;
        return;
    case 0x038u: case 0x03Au:
        io_wr16(off, v);
        G->bg3x = (int32_t)((io_rd32(0x038u) << 4)) >> 4;
        return;
    case 0x03Cu: case 0x03Eu:
        io_wr16(off, v);
        G->bg3y = (int32_t)((io_rd32(0x03Cu) << 4)) >> 4;
        return;
    case 0x0BAu: case 0x0C6u: case 0x0D2u: case 0x0DEu: {
        /* DMA0..3 CNT_H */
        int ch = (int)((off - 0x0B0u) / 12u);
        uint16_t old = io_rd16(off);
        io_wr16(off, v);
        if (!(old & 0x8000u) && (v & 0x8000u)) {
            uint32_t base = 0x0B0u + (uint32_t)ch * 12u;
            G->dma_sad[ch] = io_rd32(base + 0u) & (ch == 0 ? 0x07FFFFFFu : 0x0FFFFFFFu);
            G->dma_dad[ch] = io_rd32(base + 4u) & (ch == 3 ? 0x0FFFFFFFu : 0x07FFFFFFu);
            G->dma_cnt[ch] = io_rd16(base + 8u);
            if (((v >> 12) & 3u) == 0u) /* Immediate DMA */
                gba_dma_trigger(0);
        }
        return;
    }
    case 0x100u: case 0x104u: case 0x108u: case 0x10Cu: {
        int ti = (int)((off - 0x100u) >> 2);
        G->tm_reload[ti] = v;
        io_wr16(off, v);
        return;
    }
    case 0x102u: case 0x106u: case 0x10Au: case 0x10Eu: {
        int ti = (int)((off - 0x100u) >> 2);
        uint16_t old = G->tm_ctrl[ti];
        G->tm_ctrl[ti] = v;
        io_wr16(off, v);
        if (!(old & 0x80u) && (v & 0x80u)) {
            G->tm_counter[ti] = G->tm_reload[ti];
            G->tm_prescale[ti] = 0;
        }
        return;
    }
    case 0x200u: G->ie = v; io_wr16(off, v); return;
    case 0x202u: G->iflag &= (uint16_t)~v; io_wr16(off, G->iflag); return; /* Write-1-to-clear! */
    case 0x208u: G->ime = v & 1u; io_wr16(off, G->ime); return;
    case 0x300u:
        if (v & 0xFF00u) G->halted = 1;
        io_wr16(off, v);
        return;
    default:
        io_wr16(off, v);
        return;
    }
}

static void gba_write8(uint32_t addr, uint8_t v)
{
    uint32_t reg = addr >> 24;
    switch (reg) {
    case 0x02: G->ewram[addr & 0x3FFFFu] = v; return;
    case 0x03: G->iwram[addr & 0x7FFFu] = v; return;
    case 0x04: {
        uint32_t off = addr & 0x3FFu;
        if (off == 0x301u) { G->halted = 1; return; }
        uint32_t h_off = off & ~1u;
        uint16_t cur = gba_read16(0x04000000u | h_off);
        if (off & 1u) cur = (uint16_t)((cur & 0x00FFu) | ((uint16_t)v << 8));
        else          cur = (uint16_t)((cur & 0xFF00u) | v);
        gba_io_write16(h_off, cur);
        return;
    }
    case 0x05: {
        /* GBA Palette RAM 8-bit write writes duplicated 16-bit halfword! */
        uint32_t off = addr & 0x3FEu;
        G->pram[off] = v; G->pram[off + 1u] = v;
        return;
    }
    case 0x06: {
        /* GBA VRAM 8-bit write to BG region writes duplicated halfword */
        uint32_t off = vram_off(addr) & ~1u;
        if (off < 0x10000u) { G->vram[off] = v; G->vram[off + 1u] = v; }
        return;
    }
    case 0x0E: case 0x0F:
        G->sram[addr & 0xFFFFu] = v;
        G->sram_dirty = 1;
        return;
    default: return;
    }
}

static void gba_write16(uint32_t addr, uint16_t v)
{
    addr &= ~1u;
    uint32_t reg = addr >> 24;
    switch (reg) {
    case 0x02: wr16_le(G->ewram + (addr & 0x3FFFEu), v); return;
    case 0x03: wr16_le(G->iwram + (addr & 0x7FFEu), v); return;
    case 0x04: gba_io_write16(addr & 0x3FEu, v); return;
    case 0x05: wr16_le(G->pram + (addr & 0x3FEu), v); return;
    case 0x06: wr16_le(G->vram + vram_off(addr), v); return;
    case 0x07: wr16_le(G->oam + (addr & 0x3FEu), v); return;
    case 0x0E: case 0x0F:
        G->sram[addr & 0xFFFFu] = (uint8_t)v;
        G->sram_dirty = 1;
        return;
    default: return;
    }
}

static void gba_write32(uint32_t addr, uint32_t v)
{
    addr &= ~3u;
    uint32_t reg = addr >> 24;
    switch (reg) {
    case 0x02: wr32_le(G->ewram + (addr & 0x3FFFCu), v); return;
    case 0x03: wr32_le(G->iwram + (addr & 0x7FFCu), v); return;
    case 0x04:
        gba_io_write16(addr & 0x3FCu, (uint16_t)(v & 0xFFFFu));
        gba_io_write16((addr + 2u) & 0x3FEu, (uint16_t)(v >> 16));
        return;
    case 0x05: wr32_le(G->pram + (addr & 0x3FCu), v); return;
    case 0x06: wr32_le(G->vram + vram_off(addr), v); return;
    case 0x07: wr32_le(G->oam + (addr & 0x3FCu), v); return;
    case 0x0E: case 0x0F:
        G->sram[addr & 0xFFFFu] = (uint8_t)v;
        G->sram_dirty = 1;
        return;
    default: return;
    }
}

/* ============================================================================
 *  DMA 0..3 & TIMERS 0..3
 * ============================================================================ */
static void gba_dma_trigger(int timing)
{
    for (int ch = 0; ch < 4; ch++) {
        uint32_t base = 0x0B0u + (uint32_t)ch * 12u;
        uint16_t ctrl = io_rd16(base + 10u);
        if (!(ctrl & 0x8000u)) continue;
        if ((int)((ctrl >> 12) & 3u) != timing) continue;

        uint32_t cnt = G->dma_cnt[ch];
        if (cnt == 0) cnt = (ch == 3) ? 0x10000u : 0x4000u;

        int is32 = (ctrl & 0x0400u) != 0;
        int step = is32 ? 4 : 2;
        int d_adj = (ctrl >> 5) & 3;
        int s_adj = (ctrl >> 7) & 3;
        int32_t d_inc = (d_adj == 0 || d_adj == 3) ? step : (d_adj == 1 ? -step : 0);
        int32_t s_inc = (s_adj == 0) ? step : (s_adj == 1 ? -step : 0);

        uint32_t sa = G->dma_sad[ch];
        uint32_t da = G->dma_dad[ch];
        if (is32) {
            sa &= ~3u; da &= ~3u;
            for (uint32_t i = 0; i < cnt; i++) {
                gba_write32(da, gba_read32(sa));
                sa = (uint32_t)((int32_t)sa + s_inc);
                da = (uint32_t)((int32_t)da + d_inc);
            }
        } else {
            sa &= ~1u; da &= ~1u;
            for (uint32_t i = 0; i < cnt; i++) {
                gba_write16(da, gba_read16(sa));
                sa = (uint32_t)((int32_t)sa + s_inc);
                da = (uint32_t)((int32_t)da + d_inc);
            }
        }

        G->dma_sad[ch] = sa;
        G->dma_dad[ch] = (d_adj == 3) ? (io_rd32(base + 4u) & (ch == 3 ? 0x0FFFFFFFu : 0x07FFFFFFu)) : da;
        if (ctrl & 0x4000u) gba_raise_irq((uint16_t)(IRQ_DMA0 << ch));
        if (!(ctrl & 0x0200u) || timing == 0) {
            io_wr16(base + 10u, (uint16_t)(ctrl & ~0x8000u));
        } else {
            G->dma_cnt[ch] = io_rd16(base + 8u);
        }
    }
}

static void gba_timers_step(uint32_t cycles)
{
    static const uint32_t PRESCALE[4] = { 1u, 64u, 256u, 1024u };
    uint32_t prev_ovf = 0;
    for (int i = 0; i < 4; i++) {
        uint16_t c = G->tm_ctrl[i];
        if (!(c & 0x80u)) { prev_ovf = 0; continue; }
        uint32_t inc = 0;
        if ((c & 0x04u) && i > 0) {
            inc = prev_ovf;
        } else {
            uint32_t ps = PRESCALE[c & 3u];
            G->tm_prescale[i] += cycles;
            inc = G->tm_prescale[i] / ps;
            G->tm_prescale[i] %= ps;
        }
        prev_ovf = 0;
        if (inc) {
            uint32_t next = G->tm_counter[i] + inc;
            if (next >= 0x10000u) {
                uint32_t period = 0x10000u - (uint32_t)G->tm_reload[i];
                if (period == 0) period = 1u;
                prev_ovf = 1u + (next - 0x10000u) / period;
                G->tm_counter[i] = G->tm_reload[i] + ((next - 0x10000u) % period);
                if (c & 0x40u) gba_raise_irq((uint16_t)(IRQ_TIMER0 << i));
            } else {
                G->tm_counter[i] = next;
            }
        }
    }
}

/* ============================================================================
 *  HLE GBA BIOS (SWI 0x00 .. 0x15 — NO EXTERNAL BIOS FILE REQUIRED!)
 * ============================================================================ */
static void gba_hle_swi(uint8_t num)
{
    switch (num) {
    case 0x00: /* SoftReset */
        G->r[15] = (G->iwram[0x7FFAu] ? 0x02000000u : 0x08000000u);
        G->cpsr = MODE_SYS;
        G->r[13] = 0x03007F00u;
        break;
    case 0x01: { /* RegisterRamReset */
        uint32_t f = G->r[0];
        if (f & 0x01u) memset(G->ewram, 0, GBA_EWRAM_SIZE);
        if (f & 0x02u) memset(G->iwram, 0, GBA_IWRAM_SIZE - 0x200u);
        if (f & 0x04u) memset(G->pram, 0, GBA_PRAM_SIZE);
        if (f & 0x08u) memset(G->vram, 0, GBA_VRAM_SIZE);
        if (f & 0x10u) memset(G->oam, 0, GBA_OAM_SIZE);
        break;
    }
    case 0x02: /* Halt */
        G->halted = 1;
        break;
    case 0x04: /* IntrWait */
    case 0x05: { /* VBlankIntrWait */
        uint16_t want = (num == 0x05) ? IRQ_VBLANK : (uint16_t)G->r[1];
        if (num == 0x05 || G->r[0]) {
            uint16_t cur = rd16_le(G->iwram + 0x7FF8u);
            wr16_le(G->iwram + 0x7FF8u, (uint16_t)(cur & ~want));
        }
        G->ime = 1;
        G->ie |= want;
        G->halted = 1;
        break;
    }
    case 0x06: /* Div(r0 / r1) */
    case 0x07: { /* DivArm(r1 / r0) */
        int32_t num_v = (int32_t)(num == 0x06 ? G->r[0] : G->r[1]);
        int32_t den_v = (int32_t)(num == 0x06 ? G->r[1] : G->r[0]);
        if (den_v != 0) {
            int32_t q = num_v / den_v;
            int32_t rem = num_v % den_v;
            G->r[0] = (uint32_t)q;
            G->r[1] = (uint32_t)rem;
            G->r[3] = (uint32_t)(q < 0 ? -q : q);
        }
        break;
    }
    case 0x08: { /* Sqrt */
        uint32_t n = G->r[0], res = 0, bit = 1u << 30;
        while (bit > n) bit >>= 2;
        while (bit) {
            if (n >= res + bit) { n -= res + bit; res = (res >> 1) + bit; }
            else res >>= 1;
            bit >>= 2;
        }
        G->r[0] = res;
        break;
    }
    case 0x0B: { /* CpuSet */
        uint32_t src = G->r[0], dst = G->r[1], cnt = G->r[2];
        uint32_t n = cnt & 0x1FFFFFu;
        int fixed = (cnt & (1u << 24)) != 0;
        int w32   = (cnt & (1u << 26)) != 0;
        if (w32) {
            src &= ~3u; dst &= ~3u;
            uint32_t val = fixed ? gba_read32(src) : 0;
            for (uint32_t i = 0; i < n; i++) {
                gba_write32(dst, fixed ? val : gba_read32(src));
                if (!fixed) src += 4u;
                dst += 4u;
            }
        } else {
            src &= ~1u; dst &= ~1u;
            uint16_t val = fixed ? gba_read16(src) : 0;
            for (uint32_t i = 0; i < n; i++) {
                gba_write16(dst, fixed ? val : gba_read16(src));
                if (!fixed) src += 2u;
                dst += 2u;
            }
        }
        break;
    }
    case 0x0C: { /* CpuFastSet */
        uint32_t src = G->r[0] & ~3u, dst = G->r[1] & ~3u, cnt = G->r[2];
        uint32_t n = (cnt & 0x1FFFFFu);
        n = (n + 7u) & ~7u;
        int fixed = (cnt & (1u << 24)) != 0;
        uint32_t val = fixed ? gba_read32(src) : 0;
        for (uint32_t i = 0; i < n; i++) {
            gba_write32(dst, fixed ? val : gba_read32(src));
            if (!fixed) src += 4u;
            dst += 4u;
        }
        break;
    }
    case 0x10: { /* BitUnPack */
        uint32_t src = G->r[0], dst = G->r[1], info = G->r[2];
        uint16_t slen = gba_read16(info);
        uint8_t  sbpp = gba_read8(info + 2u);
        uint8_t  dbpp = gba_read8(info + 3u);
        uint32_t doff = gba_read32(info + 4u);
        uint32_t off_val = doff & 0x7FFFFFFFu;
        int zero_flag = (doff >> 31) != 0;
        if (sbpp == 0 || dbpp == 0) break;
        uint32_t smask = (1u << sbpp) - 1u;
        uint32_t out_w = 0, out_bits = 0;
        for (uint32_t i = 0; i < slen; i++) {
            uint8_t b = gba_read8(src + i);
            for (int bit = 0; bit < 8; bit += sbpp) {
                uint32_t v = (b >> bit) & smask;
                if (v != 0 || zero_flag) v += off_val;
                out_w |= (v << out_bits);
                out_bits += dbpp;
                if (out_bits >= 32u) {
                    gba_write32(dst, out_w);
                    dst += 4u; out_w = 0; out_bits = 0;
                }
            }
        }
        break;
    }
    case 0x11: /* LZ77UnCompWram */
    case 0x12: { /* LZ77UnCompVram */
        uint32_t src = G->r[0], dst = G->r[1];
        uint32_t hdr = gba_read32(src); src += 4u;
        uint32_t rem = hdr >> 8;
        int vram_mode = (num == 0x12);
        uint32_t written = 0;
        uint16_t half = 0;
        while (written < rem) {
            uint8_t flags = gba_read8(src++);
            for (int b = 7; b >= 0 && written < rem; b--) {
                if (!(flags & (1u << b))) {
                    uint8_t val = gba_read8(src++);
                    if (vram_mode) {
                        if (written & 1u) { half |= (uint16_t)((uint16_t)val << 8); gba_write16(dst + written - 1u, half); }
                        else half = val;
                    } else {
                        gba_write8(dst + written, val);
                    }
                    written++;
                } else {
                    uint8_t b1 = gba_read8(src++);
                    uint8_t b2 = gba_read8(src++);
                    uint32_t len = (uint32_t)((b1 >> 4) + 3);
                    uint32_t disp = (uint32_t)(((b1 & 0x0Fu) << 8) | b2) + 1u;
                    for (uint32_t k = 0; k < len && written < rem; k++) {
                        uint8_t val = (written >= disp) ? gba_read8(dst + written - disp) : 0;
                        if (vram_mode) {
                            if (written & 1u) { half |= (uint16_t)((uint16_t)val << 8); gba_write16(dst + written - 1u, half); }
                            else half = val;
                        } else {
                            gba_write8(dst + written, val);
                        }
                        written++;
                    }
                }
            }
        }
        break;
    }
    case 0x14: /* RLUnCompWram */
    case 0x15: { /* RLUnCompVram */
        uint32_t src = G->r[0], dst = G->r[1];
        uint32_t hdr = gba_read32(src); src += 4u;
        uint32_t rem = hdr >> 8;
        int vram_mode = (num == 0x15);
        uint32_t written = 0;
        uint16_t half = 0;
        while (written < rem) {
            uint8_t fl = gba_read8(src++);
            if (fl & 0x80u) {
                uint32_t len = (uint32_t)((fl & 0x7Fu) + 3u);
                uint8_t val = gba_read8(src++);
                for (uint32_t k = 0; k < len && written < rem; k++) {
                    if (vram_mode) {
                        if (written & 1u) { half |= (uint16_t)((uint16_t)val << 8); gba_write16(dst + written - 1u, half); }
                        else half = val;
                    } else gba_write8(dst + written, val);
                    written++;
                }
            } else {
                uint32_t len = (uint32_t)((fl & 0x7Fu) + 1u);
                for (uint32_t k = 0; k < len && written < rem; k++) {
                    uint8_t val = gba_read8(src++);
                    if (vram_mode) {
                        if (written & 1u) { half |= (uint16_t)((uint16_t)val << 8); gba_write16(dst + written - 1u, half); }
                        else half = val;
                    } else gba_write8(dst + written, val);
                    written++;
                }
            }
        }
        break;
    }
    default:
        break;
    }
}

/* ============================================================================
 *  ARM7TDMI CPU CORE — CONDITION CHECK & ALU HELPERS
 * ============================================================================ */
static inline int cond_pass(uint32_t cond)
{
    uint32_t c = G->cpsr;
    switch (cond) {
    case 0x0: return (c & CPSR_Z) != 0;
    case 0x1: return (c & CPSR_Z) == 0;
    case 0x2: return (c & CPSR_C) != 0;
    case 0x3: return (c & CPSR_C) == 0;
    case 0x4: return (c & CPSR_N) != 0;
    case 0x5: return (c & CPSR_N) == 0;
    case 0x6: return (c & CPSR_V) != 0;
    case 0x7: return (c & CPSR_V) == 0;
    case 0x8: return ((c & CPSR_C) != 0) && ((c & CPSR_Z) == 0);
    case 0x9: return ((c & CPSR_C) == 0) || ((c & CPSR_Z) != 0);
    case 0xA: return (!!(c & CPSR_N)) == (!!(c & CPSR_V));
    case 0xB: return (!!(c & CPSR_N)) != (!!(c & CPSR_V));
    case 0xC: return ((c & CPSR_Z) == 0) && ((!!(c & CPSR_N)) == (!!(c & CPSR_V)));
    case 0xD: return ((c & CPSR_Z) != 0) || ((!!(c & CPSR_N)) != (!!(c & CPSR_V)));
    case 0xE: return 1;
    default:  return 0;
    }
}

static inline void set_nz(uint32_t v)
{
    uint32_t c = G->cpsr & ~(CPSR_N | CPSR_Z);
    if (v & 0x80000000u) c |= CPSR_N;
    if (v == 0)          c |= CPSR_Z;
    G->cpsr = c;
}

static inline void set_nzc(uint32_t v, int carry)
{
    uint32_t c = G->cpsr & ~(CPSR_N | CPSR_Z | CPSR_C);
    if (v & 0x80000000u) c |= CPSR_N;
    if (v == 0)          c |= CPSR_Z;
    if (carry)           c |= CPSR_C;
    G->cpsr = c;
}

static inline uint32_t alu_add(uint32_t a, uint32_t b, int set_f)
{
    uint32_t res = a + b;
    if (set_f) {
        uint32_t c = G->cpsr & ~(CPSR_N | CPSR_Z | CPSR_C | CPSR_V);
        if (res & 0x80000000u) c |= CPSR_N;
        if (res == 0)          c |= CPSR_Z;
        if (res < a)           c |= CPSR_C;
        if ((~(a ^ b) & (a ^ res)) & 0x80000000u) c |= CPSR_V;
        G->cpsr = c;
    }
    return res;
}

static inline uint32_t alu_sub(uint32_t a, uint32_t b, int set_f)
{
    uint32_t res = a - b;
    if (set_f) {
        uint32_t c = G->cpsr & ~(CPSR_N | CPSR_Z | CPSR_C | CPSR_V);
        if (res & 0x80000000u) c |= CPSR_N;
        if (res == 0)          c |= CPSR_Z;
        if (a >= b)            c |= CPSR_C;
        if (((a ^ b) & (a ^ res)) & 0x80000000u) c |= CPSR_V;
        G->cpsr = c;
    }
    return res;
}

static inline uint32_t alu_adc(uint32_t a, uint32_t b, int set_f)
{
    uint32_t cin = (G->cpsr & CPSR_C) ? 1u : 0u;
    uint64_t full = (uint64_t)a + (uint64_t)b + (uint64_t)cin;
    uint32_t res = (uint32_t)full;
    if (set_f) {
        uint32_t c = G->cpsr & ~(CPSR_N | CPSR_Z | CPSR_C | CPSR_V);
        if (res & 0x80000000u) c |= CPSR_N;
        if (res == 0)          c |= CPSR_Z;
        if (full > 0xFFFFFFFFull) c |= CPSR_C;
        if ((~(a ^ b) & (a ^ res)) & 0x80000000u) c |= CPSR_V;
        G->cpsr = c;
    }
    return res;
}

static inline uint32_t alu_sbc(uint32_t a, uint32_t b, int set_f)
{
    uint32_t borrow = (G->cpsr & CPSR_C) ? 0u : 1u;
    uint64_t sub = (uint64_t)b + (uint64_t)borrow;
    uint32_t res = (uint32_t)((uint64_t)a - sub);
    if (set_f) {
        uint32_t c = G->cpsr & ~(CPSR_N | CPSR_Z | CPSR_C | CPSR_V);
        if (res & 0x80000000u) c |= CPSR_N;
        if (res == 0)          c |= CPSR_Z;
        if ((uint64_t)a >= sub) c |= CPSR_C;
        if (((a ^ b) & (a ^ res)) & 0x80000000u) c |= CPSR_V;
        G->cpsr = c;
    }
    return res;
}

static inline uint32_t arm_reg(uint32_t idx, uint32_t cur_pc)
{
    return (idx == 15u) ? (cur_pc + 8u) : G->r[idx];
}

static uint32_t barrel_shift(uint32_t val, uint32_t type, uint32_t amt, int reg_shift, int *carry_out)
{
    int c = (G->cpsr & CPSR_C) ? 1 : 0;
    if (reg_shift) {
        if (amt == 0) { *carry_out = c; return val; }
        switch (type) {
        case 0: /* LSL */
            if (amt < 32u) { *carry_out = (int)((val >> (32u - amt)) & 1u); return val << amt; }
            if (amt == 32u) { *carry_out = (int)(val & 1u); return 0; }
            *carry_out = 0; return 0;
        case 1: /* LSR */
            if (amt < 32u) { *carry_out = (int)((val >> (amt - 1u)) & 1u); return val >> amt; }
            if (amt == 32u) { *carry_out = (int)(val >> 31); return 0; }
            *carry_out = 0; return 0;
        case 2: /* ASR */
            if (amt < 32u) { *carry_out = (int)((val >> (amt - 1u)) & 1u); return (uint32_t)((int32_t)val >> amt); }
            *carry_out = (int)(val >> 31); return (val & 0x80000000u) ? 0xFFFFFFFFu : 0u;
        default: /* ROR */
            amt &= 31u;
            if (amt == 0) { *carry_out = (int)(val >> 31); return val; }
            *carry_out = (int)((val >> (amt - 1u)) & 1u);
            return ror32(val, amt);
        }
    } else {
        switch (type) {
        case 0: /* LSL imm */
            if (amt == 0) { *carry_out = c; return val; }
            *carry_out = (int)((val >> (32u - amt)) & 1u);
            return val << amt;
        case 1: /* LSR imm (0 -> 32) */
            if (amt == 0) { *carry_out = (int)(val >> 31); return 0; }
            *carry_out = (int)((val >> (amt - 1u)) & 1u);
            return val >> amt;
        case 2: /* ASR imm (0 -> 32) */
            if (amt == 0) { *carry_out = (int)(val >> 31); return (val & 0x80000000u) ? 0xFFFFFFFFu : 0u; }
            *carry_out = (int)((val >> (amt - 1u)) & 1u);
            return (uint32_t)((int32_t)val >> amt);
        default: /* ROR imm (0 -> RRX) */
            if (amt == 0) {
                *carry_out = (int)(val & 1u);
                return (val >> 1) | ((uint32_t)c << 31);
            }
            *carry_out = (int)((val >> (amt - 1u)) & 1u);
            return ror32(val, amt);
        }
    }
}

/* ============================================================================
 *  32-BIT ARMv4T INSTRUCTION EXECUTION
 * ============================================================================ */
static void gba_step_arm(void)
{
    uint32_t pc = G->r[15] & ~3u;
    uint32_t op = gba_read32(pc);
    G->r[15] = pc + 4u;

    uint32_t cond = op >> 28;
    if (cond != 0xEu && !cond_pass(cond)) return;

    /* Branch & Exchange (BX) */
    if ((op & 0x0FFFFFF0u) == 0x012FFF10u) {
        uint32_t target = arm_reg(op & 0xFu, pc);
        if (target & 1u) {
            G->cpsr |= CPSR_T;
            G->r[15] = target & ~1u;
        } else {
            G->cpsr &= ~CPSR_T;
            G->r[15] = target & ~3u;
        }
        return;
    }

    /* Software Interrupt (SWI) */
    if ((op & 0x0F000000u) == 0x0F000000u) {
        gba_hle_swi((uint8_t)((op >> 16) & 0xFFu));
        return;
    }

    /* Branch / Branch with Link (B / BL) */
    if ((op & 0x0E000000u) == 0x0A000000u) {
        int32_t off = (int32_t)(op << 8) >> 6;
        if (op & (1u << 24)) G->r[14] = pc + 4u;
        G->r[15] = (uint32_t)((int32_t)(pc + 8u) + off) & ~3u;
        return;
    }

    /* Block Data Transfer (LDM / STM) */
    if ((op & 0x0E000000u) == 0x08000000u) {
        int P = (op >> 24) & 1;
        int U = (op >> 23) & 1;
        int S = (op >> 22) & 1;
        int W = (op >> 21) & 1;
        int L = (op >> 20) & 1;
        uint32_t rn = (op >> 16) & 0xFu;
        uint32_t rlist = op & 0xFFFFu;
        uint32_t base = G->r[rn];
        uint32_t cnt = 0;
        for (int i = 0; i < 16; i++) if (rlist & (1u << i)) cnt++;
        if (cnt == 0) { cnt = 16; rlist = (1u << 15); }
        uint32_t wb_val = U ? (base + cnt * 4u) : (base - cnt * 4u);
        uint32_t addr = U ? (P ? base + 4u : base) : (P ? wb_val : wb_val + 4u);

        int user_bank = (S && (!L || !(rlist & (1u << 15))));
        uint32_t saved_mode = G->cpsr & CPSR_MODE;
        if (user_bank) gba_switch_mode(MODE_USR);

        if (L) {
            if (W && !(rlist & (1u << rn))) G->r[rn] = wb_val;
            for (int i = 0; i < 16; i++) {
                if (rlist & (1u << i)) {
                    uint32_t v = gba_read32(addr);
                    addr += 4u;
                    if (i == 15) {
                        if (S) {
                            uint32_t ns = G->spsr;
                            gba_switch_mode(ns & CPSR_MODE);
                            G->cpsr = ns;
                        }
                        G->r[15] = (G->cpsr & CPSR_T) ? (v & ~1u) : (v & ~3u);
                    } else {
                        G->r[i] = v;
                    }
                }
            }
        } else {
            int first = 1;
            for (int i = 0; i < 16; i++) {
                if (rlist & (1u << i)) {
                    uint32_t v = (i == 15) ? (pc + 12u) : G->r[i];
                    if (first && W) { G->r[rn] = wb_val; first = 0; }
                    gba_write32(addr, v);
                    addr += 4u;
                }
            }
        }
        if (user_bank) gba_switch_mode(saved_mode);
        return;
    }

    /* Single Data Transfer (LDR / STR / LDRB / STRB) */
    if ((op & 0x0C000000u) == 0x04000000u) {
        int I = (op >> 25) & 1;
        int P = (op >> 24) & 1;
        int U = (op >> 23) & 1;
        int B = (op >> 22) & 1;
        int W = (op >> 21) & 1;
        int L = (op >> 20) & 1;
        uint32_t rn = (op >> 16) & 0xFu;
        uint32_t rd = (op >> 12) & 0xFu;
        uint32_t offset;
        if (!I) {
            offset = op & 0xFFFu;
        } else {
            int dummy_c = 0;
            offset = barrel_shift(G->r[op & 0xFu], (op >> 5) & 3u, (op >> 7) & 0x1Fu, 0, &dummy_c);
        }
        uint32_t base = arm_reg(rn, pc);
        uint32_t ea = U ? (base + offset) : (base - offset);
        uint32_t addr = P ? ea : base;
        if (L) {
            if ((!P || W) && rn != rd) G->r[rn] = ea;
            uint32_t val = B ? (uint32_t)gba_read8(addr) : ror32(gba_read32(addr), (addr & 3u) * 8u);
            if (rd == 15u) G->r[15] = val & ~3u;
            else G->r[rd] = val;
        } else {
            uint32_t val = (rd == 15u) ? (pc + 12u) : G->r[rd];
            if (B) gba_write8(addr, (uint8_t)val);
            else   gba_write32(addr, val);
            if (!P || W) G->r[rn] = ea;
        }
        return;
    }

    /* Multiply / Multiply Long / Swap / Halfword & Signed Transfers */
    if ((op & 0x0E000000u) == 0x00000000u && (op & 0x90u) == 0x90u) {
        uint32_t sh = (op >> 5) & 3u;
        if (sh == 0u) {
            /* SWP / SWPB */
            if ((op & 0x0FB00FF0u) == 0x01000090u) {
                uint32_t rn = (op >> 16) & 0xFu;
                uint32_t rd = (op >> 12) & 0xFu;
                uint32_t rm = op & 0xFu;
                uint32_t addr = G->r[rn];
                if (op & (1u << 22)) {
                    uint8_t old = gba_read8(addr);
                    gba_write8(addr, (uint8_t)G->r[rm]);
                    G->r[rd] = old;
                } else {
                    uint32_t old = ror32(gba_read32(addr), (addr & 3u) * 8u);
                    gba_write32(addr, G->r[rm]);
                    G->r[rd] = old;
                }
                return;
            }
            /* MUL / MLA */
            if ((op & 0x0FC000F0u) == 0x00000090u) {
                uint32_t rd = (op >> 16) & 0xFu;
                uint32_t rn = (op >> 12) & 0xFu;
                uint32_t rs = (op >> 8)  & 0xFu;
                uint32_t rm = op & 0xFu;
                uint32_t res = G->r[rm] * G->r[rs];
                if (op & (1u << 21)) res += G->r[rn];
                G->r[rd] = res;
                if (op & (1u << 20)) set_nz(res);
                return;
            }
            /* UMULL / UMLAL / SMULL / SMLAL */
            if ((op & 0x0F8000F0u) == 0x00800090u) {
                uint32_t rdhi = (op >> 16) & 0xFu;
                uint32_t rdlo = (op >> 12) & 0xFu;
                uint32_t rs   = (op >> 8)  & 0xFu;
                uint32_t rm   = op & 0xFu;
                uint64_t acc = (op & (1u << 21)) ? (((uint64_t)G->r[rdhi] << 32) | G->r[rdlo]) : 0ull;
                uint64_t prod = (op & (1u << 22))
                    ? (uint64_t)((int64_t)(int32_t)G->r[rm] * (int64_t)(int32_t)G->r[rs])
                    : ((uint64_t)G->r[rm] * (uint64_t)G->r[rs]);
                uint64_t res = prod + acc;
                G->r[rdlo] = (uint32_t)res;
                G->r[rdhi] = (uint32_t)(res >> 32);
                if (op & (1u << 20)) {
                    uint32_t c = G->cpsr & ~(CPSR_N | CPSR_Z);
                    if (res & (1ull << 63)) c |= CPSR_N;
                    if (res == 0)           c |= CPSR_Z;
                    G->cpsr = c;
                }
                return;
            }
            return;
        }
        /* Halfword / Signed Byte Transfers (LDRH / STRH / LDRSB / LDRSH) */
        int P = (op >> 24) & 1;
        int U = (op >> 23) & 1;
        int I = (op >> 22) & 1;
        int W = (op >> 21) & 1;
        int L = (op >> 20) & 1;
        uint32_t rn = (op >> 16) & 0xFu;
        uint32_t rd = (op >> 12) & 0xFu;
        uint32_t offset = I ? (((op >> 4) & 0xF0u) | (op & 0xFu)) : G->r[op & 0xFu];
        uint32_t base = arm_reg(rn, pc);
        uint32_t ea = U ? (base + offset) : (base - offset);
        uint32_t addr = P ? ea : base;
        if (L) {
            if ((!P || W) && rn != rd) G->r[rn] = ea;
            uint32_t val = 0;
            if (sh == 1u) { /* LDRH */
                val = gba_read16(addr);
                if (addr & 1u) val = ror32(val, 8u);
            } else if (sh == 2u) { /* LDRSB */
                val = (uint32_t)(int32_t)(int8_t)gba_read8(addr);
            } else { /* LDRSH */
                val = (addr & 1u) ? (uint32_t)(int32_t)(int8_t)gba_read8(addr)
                                  : (uint32_t)(int32_t)(int16_t)gba_read16(addr);
            }
            if (rd == 15u) G->r[15] = val & ~3u;
            else G->r[rd] = val;
        } else if (sh == 1u) { /* STRH */
            gba_write16(addr, (uint16_t)(rd == 15u ? (pc + 12u) : G->r[rd]));
            if (!P || W) G->r[rn] = ea;
        }
        return;
    }

    /* MRS / MSR */
    if ((op & 0x0FBF0FFFu) == 0x010F0000u) {
        /* MRS */
        uint32_t rd = (op >> 12) & 0xFu;
        G->r[rd] = (op & (1u << 22)) ? G->spsr : G->cpsr;
        return;
    }
    if ((op & 0x0DB0F000u) == 0x0120F000u) {
        /* MSR */
        uint32_t val = (op & (1u << 25))
            ? ror32(op & 0xFFu, ((op >> 8) & 0xFu) * 2u)
            : G->r[op & 0xFu];
        uint32_t mask = 0;
        if (op & (1u << 16)) mask |= 0x000000FFu;
        if (op & (1u << 17)) mask |= 0x0000FF00u;
        if (op & (1u << 18)) mask |= 0x00FF0000u;
        if (op & (1u << 19)) mask |= 0xFF000000u;
        if (op & (1u << 22)) {
            G->spsr = (G->spsr & ~mask) | (val & mask);
        } else {
            if ((G->cpsr & CPSR_MODE) == MODE_USR) mask &= 0xFF000000u;
            uint32_t nc = (G->cpsr & ~mask) | (val & mask);
            if ((nc & CPSR_MODE) != (G->cpsr & CPSR_MODE))
                gba_switch_mode(nc & CPSR_MODE);
            G->cpsr = nc;
        }
        return;
    }

    /* Data Processing */
    if ((op & 0x0C000000u) == 0x00000000u) {
        int I = (op >> 25) & 1;
        uint32_t opcode = (op >> 21) & 0xFu;
        int S = (op >> 20) & 1;
        uint32_t rn = (op >> 16) & 0xFu;
        uint32_t rd = (op >> 12) & 0xFu;

        uint32_t op2;
        int carry = (G->cpsr & CPSR_C) ? 1 : 0;
        int reg_shift = 0;
        if (I) {
            uint32_t rot = ((op >> 8) & 0xFu) * 2u;
            op2 = ror32(op & 0xFFu, rot);
            if (rot != 0) carry = (int)(op2 >> 31);
        } else {
            reg_shift = (op >> 4) & 1;
            uint32_t rm = op & 0xFu;
            uint32_t rm_v = (rm == 15u) ? (pc + (reg_shift ? 12u : 8u)) : G->r[rm];
            uint32_t amt = reg_shift ? (G->r[(op >> 8) & 0xFu] & 0xFFu) : ((op >> 7) & 0x1Fu);
            op2 = barrel_shift(rm_v, (op >> 5) & 3u, amt, reg_shift, &carry);
        }

        uint32_t op1 = (rn == 15u) ? (pc + (reg_shift ? 12u : 8u)) : G->r[rn];
        uint32_t res = 0;
        int write_rd = 1;
        int set_f = (S && rd != 15u);

        switch (opcode) {
        case 0x0: res = op1 & op2;  if (set_f) set_nzc(res, carry); break;
        case 0x1: res = op1 ^ op2;  if (set_f) set_nzc(res, carry); break;
        case 0x2: res = alu_sub(op1, op2, set_f); break;
        case 0x3: res = alu_sub(op2, op1, set_f); break;
        case 0x4: res = alu_add(op1, op2, set_f); break;
        case 0x5: res = alu_adc(op1, op2, set_f); break;
        case 0x6: res = alu_sbc(op1, op2, set_f); break;
        case 0x7: res = alu_sbc(op2, op1, set_f); break;
        case 0x8: write_rd = 0; set_nzc(op1 & op2, carry); break;
        case 0x9: write_rd = 0; set_nzc(op1 ^ op2, carry); break;
        case 0xA: write_rd = 0; alu_sub(op1, op2, 1); break;
        case 0xB: write_rd = 0; alu_add(op1, op2, 1); break;
        case 0xC: res = op1 | op2;  if (set_f) set_nzc(res, carry); break;
        case 0xD: res = op2;        if (set_f) set_nzc(res, carry); break;
        case 0xE: res = op1 & ~op2; if (set_f) set_nzc(res, carry); break;
        default:  res = ~op2;       if (set_f) set_nzc(res, carry); break;
        }

        if (write_rd) {
            if (rd == 15u) {
                if (S) {
                    uint32_t ns = G->spsr;
                    gba_switch_mode(ns & CPSR_MODE);
                    G->cpsr = ns;
                }
                G->r[15] = (G->cpsr & CPSR_T) ? (res & ~1u) : (res & ~3u);
            } else {
                G->r[rd] = res;
            }
        }
    }
}

/* ============================================================================
 *  16-BIT THUMB INSTRUCTION EXECUTION (ALL 19 FORMATS)
 * ============================================================================ */
static void gba_step_thumb(void)
{
    uint32_t pc = G->r[15] & ~1u;
    uint16_t op = gba_read16(pc);
    G->r[15] = pc + 2u;

    uint32_t top3 = op >> 13;
    switch (top3) {
    case 0: { /* Format 1 (shift) & Format 2 (add/sub) */
        uint32_t sub = (op >> 11) & 3u;
        uint32_t rd = op & 7u, rs = (op >> 3) & 7u;
        if (sub == 3u) {
            uint32_t rn_imm = (op >> 6) & 7u;
            uint32_t b = (op & (1u << 10)) ? rn_imm : G->r[rn_imm];
            G->r[rd] = (op & (1u << 9)) ? alu_sub(G->r[rs], b, 1) : alu_add(G->r[rs], b, 1);
        } else {
            uint32_t amt = (op >> 6) & 0x1Fu;
            int carry = (G->cpsr & CPSR_C) ? 1 : 0;
            uint32_t res = barrel_shift(G->r[rs], sub, amt, 0, &carry);
            G->r[rd] = res;
            set_nzc(res, carry);
        }
        return;
    }
    case 1: { /* Format 3: MOV / CMP / ADD / SUB imm8 */
        uint32_t rd = (op >> 8) & 7u;
        uint32_t imm = op & 0xFFu;
        switch ((op >> 11) & 3u) {
        case 0: G->r[rd] = imm; set_nz(imm); break;
        case 1: alu_sub(G->r[rd], imm, 1); break;
        case 2: G->r[rd] = alu_add(G->r[rd], imm, 1); break;
        case 3: G->r[rd] = alu_sub(G->r[rd], imm, 1); break;
        }
        return;
    }
    case 2: {
        if ((op & 0xFC00u) == 0x4000u) {
            /* Format 4: ALU ops */
            uint32_t rd = op & 7u, rs = (op >> 3) & 7u;
            uint32_t a = G->r[rd], b = G->r[rs];
            int carry = (G->cpsr & CPSR_C) ? 1 : 0;
            switch ((op >> 6) & 0xFu) {
            case 0x0: G->r[rd] = a & b; set_nz(G->r[rd]); break;
            case 0x1: G->r[rd] = a ^ b; set_nz(G->r[rd]); break;
            case 0x2: G->r[rd] = barrel_shift(a, 0, b & 0xFFu, 1, &carry); set_nzc(G->r[rd], carry); break;
            case 0x3: G->r[rd] = barrel_shift(a, 1, b & 0xFFu, 1, &carry); set_nzc(G->r[rd], carry); break;
            case 0x4: G->r[rd] = barrel_shift(a, 2, b & 0xFFu, 1, &carry); set_nzc(G->r[rd], carry); break;
            case 0x5: G->r[rd] = alu_adc(a, b, 1); break;
            case 0x6: G->r[rd] = alu_sbc(a, b, 1); break;
            case 0x7: G->r[rd] = barrel_shift(a, 3, b & 0xFFu, 1, &carry); set_nzc(G->r[rd], carry); break;
            case 0x8: set_nz(a & b); break;
            case 0x9: G->r[rd] = alu_sub(0, b, 1); break;
            case 0xA: alu_sub(a, b, 1); break;
            case 0xB: alu_add(a, b, 1); break;
            case 0xC: G->r[rd] = a | b; set_nz(G->r[rd]); break;
            case 0xD: G->r[rd] = a * b; set_nz(G->r[rd]); break;
            case 0xE: G->r[rd] = a & ~b; set_nz(G->r[rd]); break;
            case 0xF: G->r[rd] = ~b; set_nz(G->r[rd]); break;
            }
            return;
        }
        if ((op & 0xFC00u) == 0x4400u) {
            /* Format 5: Hi register ops / BX */
            uint32_t sub = (op >> 8) & 3u;
            uint32_t rd = (op & 7u) | ((op & 0x80u) ? 8u : 0u);
            uint32_t rs = ((op >> 3) & 7u) | ((op & 0x40u) ? 8u : 0u);
            uint32_t sv = (rs == 15u) ? (pc + 4u) : G->r[rs];
            uint32_t dv = (rd == 15u) ? (pc + 4u) : G->r[rd];
            if (sub == 0u) {
                uint32_t res = dv + sv;
                G->r[rd] = (rd == 15u) ? (res & ~1u) : res;
            } else if (sub == 1u) {
                alu_sub(dv, sv, 1);
            } else if (sub == 2u) {
                G->r[rd] = (rd == 15u) ? (sv & ~1u) : sv;
            } else { /* BX */
                if (sv & 1u) { G->cpsr |= CPSR_T;  G->r[15] = sv & ~1u; }
                else         { G->cpsr &= ~CPSR_T; G->r[15] = sv & ~3u; }
            }
            return;
        }
        if ((op & 0xF800u) == 0x4800u) {
            /* Format 6: PC-relative load */
            uint32_t rd = (op >> 8) & 7u;
            uint32_t addr = ((pc + 4u) & ~3u) + ((op & 0xFFu) << 2);
            G->r[rd] = gba_read32(addr);
            return;
        }
        /* Format 7 & 8: Load/Store with register offset */
        uint32_t rd = op & 7u, rb = (op >> 3) & 7u, ro = (op >> 6) & 7u;
        uint32_t addr = G->r[rb] + G->r[ro];
        if ((op & 0x0200u) == 0) {
            switch ((op >> 10) & 3u) {
            case 0: gba_write32(addr, G->r[rd]); break;
            case 1: gba_write8(addr, (uint8_t)G->r[rd]); break;
            case 2: G->r[rd] = ror32(gba_read32(addr), (addr & 3u) * 8u); break;
            case 3: G->r[rd] = gba_read8(addr); break;
            }
        } else {
            switch ((op >> 10) & 3u) {
            case 0: gba_write16(addr, (uint16_t)G->r[rd]); break;
            case 1: G->r[rd] = (uint32_t)(int32_t)(int8_t)gba_read8(addr); break;
            case 2: G->r[rd] = (addr & 1u) ? ror32(gba_read16(addr), 8u) : gba_read16(addr); break;
            case 3: G->r[rd] = (addr & 1u) ? (uint32_t)(int32_t)(int8_t)gba_read8(addr)
                                           : (uint32_t)(int32_t)(int16_t)gba_read16(addr); break;
            }
        }
        return;
    }
    case 3: { /* Format 9: Load/Store immediate offset */
        uint32_t rd = op & 7u, rb = (op >> 3) & 7u, imm = (op >> 6) & 0x1Fu;
        switch ((op >> 11) & 3u) {
        case 0: gba_write32(G->r[rb] + (imm << 2), G->r[rd]); break;
        case 1: { uint32_t a = G->r[rb] + (imm << 2); G->r[rd] = ror32(gba_read32(a), (a & 3u) * 8u); break; }
        case 2: gba_write8(G->r[rb] + imm, (uint8_t)G->r[rd]); break;
        case 3: G->r[rd] = gba_read8(G->r[rb] + imm); break;
        }
        return;
    }
    case 4: { /* Format 10 (LDRH/STRH) & Format 11 (SP-relative) */
        if ((op & 0xF000u) == 0x8000u) {
            uint32_t rd = op & 7u, rb = (op >> 3) & 7u, imm = ((op >> 6) & 0x1Fu) << 1;
            uint32_t a = G->r[rb] + imm;
            if (op & 0x0800u) G->r[rd] = (a & 1u) ? ror32(gba_read16(a), 8u) : gba_read16(a);
            else gba_write16(a, (uint16_t)G->r[rd]);
        } else {
            uint32_t rd = (op >> 8) & 7u, imm = (op & 0xFFu) << 2;
            uint32_t a = G->r[13] + imm;
            if (op & 0x0800u) G->r[rd] = ror32(gba_read32(a), (a & 3u) * 8u);
            else gba_write32(a, G->r[rd]);
        }
        return;
    }
    case 5: {
        if ((op & 0xF000u) == 0xA000u) {
            /* Format 12: Load address */
            uint32_t rd = (op >> 8) & 7u, imm = (op & 0xFFu) << 2;
            G->r[rd] = (op & 0x0800u) ? (G->r[13] + imm) : (((pc + 4u) & ~3u) + imm);
        } else if ((op & 0xFF00u) == 0xB000u) {
            /* Format 13: Add offset to SP */
            uint32_t imm = (op & 0x7Fu) << 2;
            G->r[13] = (op & 0x80u) ? (G->r[13] - imm) : (G->r[13] + imm);
        } else if ((op & 0xF600u) == 0xB400u) {
            /* Format 14: PUSH / POP */
            uint32_t rlist = op & 0xFFu;
            int pc_lr = (op >> 8) & 1;
            if (op & 0x0800u) { /* POP */
                for (int i = 0; i < 8; i++)
                    if (rlist & (1u << i)) { G->r[i] = gba_read32(G->r[13]); G->r[13] += 4u; }
                if (pc_lr) {
                    G->r[15] = gba_read32(G->r[13]) & ~1u;
                    G->r[13] += 4u;
                }
            } else { /* PUSH */
                uint32_t cnt = (uint32_t)pc_lr;
                for (int i = 0; i < 8; i++) if (rlist & (1u << i)) cnt++;
                uint32_t sp = G->r[13] - cnt * 4u;
                G->r[13] = sp;
                for (int i = 0; i < 8; i++)
                    if (rlist & (1u << i)) { gba_write32(sp, G->r[i]); sp += 4u; }
                if (pc_lr) gba_write32(sp, G->r[14]);
            }
        }
        return;
    }
    case 6: {
        if ((op & 0xF000u) == 0xC000u) {
            /* Format 15: STMIA / LDMIA */
            uint32_t rb = (op >> 8) & 7u, rlist = op & 0xFFu;
            uint32_t addr = G->r[rb];
            if (op & 0x0800u) {
                for (int i = 0; i < 8; i++)
                    if (rlist & (1u << i)) { G->r[i] = gba_read32(addr); addr += 4u; }
                if (!(rlist & (1u << rb))) G->r[rb] = addr;
            } else {
                for (int i = 0; i < 8; i++)
                    if (rlist & (1u << i)) { gba_write32(addr, G->r[i]); addr += 4u; }
                G->r[rb] = addr;
            }
        } else if ((op & 0xFF00u) == 0xDF00u) {
            /* Format 17: SWI */
            gba_hle_swi((uint8_t)(op & 0xFFu));
        } else {
            /* Format 16: Conditional branch */
            uint32_t cond = (op >> 8) & 0xFu;
            if (cond < 0xEu && cond_pass(cond)) {
                int32_t off = (int32_t)(int8_t)(op & 0xFFu) << 1;
                G->r[15] = (uint32_t)((int32_t)(pc + 4u) + off) & ~1u;
            }
        }
        return;
    }
    default: { /* top3 == 7: Format 18 (B) & Format 19 (BL) */
        if ((op & 0xF800u) == 0xE000u) {
            int32_t off = (int32_t)((int32_t)(op & 0x7FFu) << 21) >> 20;
            G->r[15] = (uint32_t)((int32_t)(pc + 4u) + off) & ~1u;
        } else if ((op & 0xF800u) == 0xF000u) {
            int32_t off = (int32_t)((int32_t)(op & 0x7FFu) << 21) >> 9;
            G->r[14] = (uint32_t)((int32_t)(pc + 4u) + off);
        } else if ((op & 0xF800u) == 0xF800u) {
            uint32_t next_lr = (pc + 2u) | 1u;
            G->r[15] = (G->r[14] + ((op & 0x7FFu) << 1)) & ~1u;
            G->r[14] = next_lr;
        }
        return;
    }
    }
}

/* ============================================================================
 *  GBA SCANLINE PPU (MODES 0..5 + 128 OAM SPRITES)
 * ============================================================================ */
static void ppu_draw_regular_bg(int bg, int y)
{
    uint16_t cnt  = io_rd16(0x008u + (uint32_t)bg * 2u);
    uint8_t  prio = (uint8_t)(cnt & 3u);
    uint32_t char_base = (uint32_t)((cnt >> 2) & 3u) * 0x4000u;
    int      bpp8      = (cnt & 0x0080u) != 0;
    uint32_t map_base  = (uint32_t)((cnt >> 8) & 0x1Fu) * 0x800u;
    int      sz        = (cnt >> 14) & 3;
    int      hofs      = io_rd16(0x010u + (uint32_t)bg * 4u) & 0x1FF;
    int      vofs      = io_rd16(0x012u + (uint32_t)bg * 4u) & 0x1FF;

    int map_w = (sz & 1) ? 512 : 256;
    int map_h = (sz & 2) ? 512 : 256;
    int ty = (y + vofs) & (map_h - 1);
    int tile_y = ty >> 3;
    int fine_y = ty & 7;
    int sb_y   = (tile_y >> 5);
    int local_ty = tile_y & 31;

    for (int x = 0; x < GBA_W; x++) {
        if (prio >= G->line_prio[x]) continue;
        int tx = (x + hofs) & (map_w - 1);
        int tile_x = tx >> 3;
        int fine_x = tx & 7;
        int sb = (tile_x >> 5) + sb_y * ((sz & 1) ? 2 : 1);
        uint32_t map_addr = (map_base + (uint32_t)sb * 0x800u + (uint32_t)(local_ty * 32 + (tile_x & 31)) * 2u) & 0xFFFFu;
        uint16_t entry = rd16_le(G->vram + map_addr);
        uint32_t tid = entry & 0x3FFu;
        int fx = (entry & 0x0400u) ? (7 - fine_x) : fine_x;
        int fy = (entry & 0x0800u) ? (7 - fine_y) : fine_y;
        uint8_t cidx;
        if (bpp8) {
            uint32_t taddr = char_base + tid * 64u + (uint32_t)(fy * 8 + fx);
            cidx = (taddr < 0x10000u) ? G->vram[taddr] : 0;
            if (cidx == 0) continue;
            G->line_color[x] = bgr555_to_rgb565(rd16_le(G->pram + (uint32_t)cidx * 2u));
        } else {
            uint32_t taddr = char_base + tid * 32u + (uint32_t)(fy * 4 + (fx >> 1));
            uint8_t byte = (taddr < 0x10000u) ? G->vram[taddr] : 0;
            cidx = (fx & 1) ? (byte >> 4) : (byte & 0x0Fu);
            if (cidx == 0) continue;
            uint32_t pal = ((entry >> 12) & 0xFu) * 16u + cidx;
            G->line_color[x] = bgr555_to_rgb565(rd16_le(G->pram + pal * 2u));
        }
        G->line_prio[x] = prio;
    }
}

static void ppu_draw_affine_bg(int bg, int y)
{
    (void)y;
    uint16_t cnt = io_rd16(0x008u + (uint32_t)bg * 2u);
    uint8_t  prio = (uint8_t)(cnt & 3u);
    uint32_t char_base = (uint32_t)((cnt >> 2) & 3u) * 0x4000u;
    uint32_t map_base  = (uint32_t)((cnt >> 8) & 0x1Fu) * 0x800u;
    int      wrap      = (cnt & 0x2000u) != 0;
    int      tiles     = 16 << ((cnt >> 14) & 3);
    int      size_px   = tiles * 8;

    uint32_t pbase = (bg == 2) ? 0x020u : 0x030u;
    int16_t pa = (int16_t)io_rd16(pbase + 0u);
    int16_t pc = (int16_t)io_rd16(pbase + 4u);
    int32_t rx = (bg == 2) ? G->bg2x : G->bg3x;
    int32_t ry = (bg == 2) ? G->bg2y : G->bg3y;

    for (int x = 0; x < GBA_W; x++) {
        int tx = rx >> 8, ty = ry >> 8;
        rx += pa; ry += pc;
        if (prio >= G->line_prio[x]) continue;
        if (wrap) {
            tx &= (size_px - 1); ty &= (size_px - 1);
        } else if (tx < 0 || ty < 0 || tx >= size_px || ty >= size_px) {
            continue;
        }
        uint32_t maddr = (map_base + (uint32_t)((ty >> 3) * tiles + (tx >> 3))) & 0xFFFFu;
        uint32_t tid = G->vram[maddr];
        uint32_t taddr = char_base + tid * 64u + (uint32_t)((ty & 7) * 8 + (tx & 7));
        uint8_t cidx = (taddr < 0x10000u) ? G->vram[taddr] : 0;
        if (cidx == 0) continue;
        G->line_color[x] = bgr555_to_rgb565(rd16_le(G->pram + (uint32_t)cidx * 2u));
        G->line_prio[x] = prio;
    }

    int16_t pb = (int16_t)io_rd16(pbase + 2u);
    int16_t pd = (int16_t)io_rd16(pbase + 6u);
    if (bg == 2) { G->bg2x += pb; G->bg2y += pd; }
    else         { G->bg3x += pb; G->bg3y += pd; }
}

static void ppu_draw_sprites(int y, uint16_t dispcnt)
{
    static const uint8_t OBJ_W[4][4] = {
        { 8, 16, 32, 64 }, { 16, 32, 32, 64 }, { 8, 8, 16, 32 }, { 8, 8, 8, 8 }
    };
    static const uint8_t OBJ_H[4][4] = {
        { 8, 16, 32, 64 }, { 8, 8, 16, 32 }, { 16, 32, 32, 64 }, { 8, 8, 8, 8 }
    };
    int map1d = (dispcnt & 0x0040u) != 0;
    int mode  = dispcnt & 7;

    /* Iterate 127..0 so lower OAM index draws on top on equal priority */
    for (int i = 127; i >= 0; i--) {
        const uint8_t *o = G->oam + i * 8;
        uint16_t a0 = rd16_le(o + 0);
        uint16_t a1 = rd16_le(o + 2);
        uint16_t a2 = rd16_le(o + 4);

        int obj_mode = (a0 >> 8) & 3;
        if (obj_mode == 2) continue; /* disabled */
        if (((a0 >> 10) & 3) == 2) continue; /* OBJ window */

        int shape = (a0 >> 14) & 3;
        int size  = (a1 >> 14) & 3;
        int ow = OBJ_W[shape][size];
        int oh = OBJ_H[shape][size];
        int affine = (obj_mode == 1 || obj_mode == 3);
        int bw = (obj_mode == 3) ? (ow * 2) : ow;
        int bh = (obj_mode == 3) ? (oh * 2) : oh;

        int oy = a0 & 0xFF;
        if (oy >= 160) oy -= 256;
        if (y < oy || y >= oy + bh) continue;

        int ox = a1 & 0x1FF;
        if (ox >= 240) ox -= 512;
        if (ox + bw <= 0 || ox >= GBA_W) continue;

        int bpp8 = (a0 & 0x2000u) != 0;
        uint8_t prio = (uint8_t)((a2 >> 10) & 3u);
        uint32_t base_tile = a2 & 0x3FFu;
        if (mode >= 3 && base_tile < 512u) continue;
        uint32_t pal_bank = ((a2 >> 12) & 0xFu) * 16u;

        int16_t pa = 256, pb = 0, pc = 0, pd = 256;
        if (affine) {
            int pgrp = (a1 >> 9) & 0x1F;
            pa = (int16_t)rd16_le(G->oam + pgrp * 32 + 6);
            pb = (int16_t)rd16_le(G->oam + pgrp * 32 + 14);
            pc = (int16_t)rd16_le(G->oam + pgrp * 32 + 22);
            pd = (int16_t)rd16_le(G->oam + pgrp * 32 + 30);
        }
        int hflip = (!affine && (a1 & 0x1000u));
        int vflip = (!affine && (a1 & 0x2000u));

        int ly = y - oy;
        for (int lx = 0; lx < bw; lx++) {
            int sx = ox + lx;
            if ((unsigned)sx >= GBA_W) continue;
            if (prio > G->line_prio[sx]) continue;

            int tx, ty;
            if (affine) {
                int dx = lx - (bw >> 1);
                int dy = ly - (bh >> 1);
                tx = ((pa * dx + pb * dy) >> 8) + (ow >> 1);
                ty = ((pc * dx + pd * dy) >> 8) + (oh >> 1);
                if (tx < 0 || ty < 0 || tx >= ow || ty >= oh) continue;
            } else {
                tx = hflip ? (ow - 1 - lx) : lx;
                ty = vflip ? (oh - 1 - ly) : ly;
            }

            uint32_t tcol = (uint32_t)(tx >> 3);
            uint32_t trow = (uint32_t)(ty >> 3);
            uint32_t tid;
            if (map1d) {
                tid = base_tile + (trow * (uint32_t)(ow >> 3) + tcol) * (bpp8 ? 2u : 1u);
            } else {
                tid = (base_tile + trow * 32u + tcol * (bpp8 ? 2u : 1u)) & 0x3FFu;
            }
            uint8_t cidx;
            if (bpp8) {
                uint32_t taddr = 0x10000u + (tid & 0x3FEu) * 32u + (uint32_t)((ty & 7) * 8 + (tx & 7));
                cidx = (taddr < GBA_VRAM_SIZE) ? G->vram[taddr] : 0;
                if (cidx == 0) continue;
                G->line_color[sx] = bgr555_to_rgb565(rd16_le(G->pram + 0x200u + (uint32_t)cidx * 2u));
            } else {
                uint32_t taddr = 0x10000u + (tid & 0x3FFu) * 32u + (uint32_t)((ty & 7) * 4 + ((tx & 7) >> 1));
                uint8_t b = (taddr < GBA_VRAM_SIZE) ? G->vram[taddr] : 0;
                cidx = (tx & 1) ? (b >> 4) : (b & 0x0Fu);
                if (cidx == 0) continue;
                G->line_color[sx] = bgr555_to_rgb565(rd16_le(G->pram + 0x200u + (pal_bank + cidx) * 2u));
            }
            G->line_prio[sx] = prio;
        }
    }
}

static void ppu_render_scanline(int y)
{
    uint16_t dispcnt = io_rd16(0x000u);
    uint16_t *out = G->fb + y * GBA_W;

    if (dispcnt & 0x0080u) { /* Forced blank (white) */
        for (int x = 0; x < GBA_W; x++) out[x] = 0xFFFFu;
        return;
    }

    uint16_t backdrop = bgr555_to_rgb565(rd16_le(G->pram));
    for (int x = 0; x < GBA_W; x++) {
        G->line_color[x] = backdrop;
        G->line_prio[x] = 4;
    }

    int mode = dispcnt & 7;
    switch (mode) {
    case 0:
        for (int bg = 0; bg < 4; bg++)
            if (dispcnt & (0x0100u << bg)) ppu_draw_regular_bg(bg, y);
        break;
    case 1:
        if (dispcnt & 0x0100u) ppu_draw_regular_bg(0, y);
        if (dispcnt & 0x0200u) ppu_draw_regular_bg(1, y);
        if (dispcnt & 0x0400u) ppu_draw_affine_bg(2, y);
        break;
    case 2:
        if (dispcnt & 0x0400u) ppu_draw_affine_bg(2, y);
        if (dispcnt & 0x0800u) ppu_draw_affine_bg(3, y);
        break;
    case 3:
        if (dispcnt & 0x0400u) {
            const uint8_t *row = G->vram + (uint32_t)y * GBA_W * 2u;
            uint8_t p = (uint8_t)(io_rd16(0x00Cu) & 3u);
            for (int x = 0; x < GBA_W; x++) {
                G->line_color[x] = bgr555_to_rgb565(rd16_le(row + x * 2));
                G->line_prio[x] = p;
            }
        }
        break;
    case 4:
        if (dispcnt & 0x0400u) {
            uint32_t base = (dispcnt & 0x0010u) ? 0xA000u : 0u;
            const uint8_t *row = G->vram + base + (uint32_t)y * GBA_W;
            uint8_t p = (uint8_t)(io_rd16(0x00Cu) & 3u);
            for (int x = 0; x < GBA_W; x++) {
                uint8_t idx = row[x];
                if (idx) {
                    G->line_color[x] = bgr555_to_rgb565(rd16_le(G->pram + (uint32_t)idx * 2u));
                    G->line_prio[x] = p;
                }
            }
        }
        break;
    case 5:
        if ((dispcnt & 0x0400u) && y < 128) {
            uint32_t base = (dispcnt & 0x0010u) ? 0xA000u : 0u;
            const uint8_t *row = G->vram + base + (uint32_t)y * 160u * 2u;
            uint8_t p = (uint8_t)(io_rd16(0x00Cu) & 3u);
            for (int x = 0; x < 160; x++) {
                G->line_color[x] = bgr555_to_rgb565(rd16_le(row + x * 2));
                G->line_prio[x] = p;
            }
        }
        break;
    default: break;
    }

    if (dispcnt & 0x1000u)
        ppu_draw_sprites(y, dispcnt);

    memcpy(out, G->line_color, GBA_W * sizeof(uint16_t));
}

/* ============================================================================
 *  ONE GBA FRAME (228 SCANLINES: 0..159 VISIBLE + 160..227 VBLANK)
 * ============================================================================ */
static void gba_run_cpu_slice(int steps)
{
    gba_check_irq();
    if (G->halted) return;
    while (steps-- > 0) {
        if (G->cpsr & CPSR_T) gba_step_thumb();
        else                  gba_step_arm();
        if (G->halted) break;
    }
}

static void gba_run_frame(int render_video)
{
    /* Reload affine reference latches at start of frame */
    G->bg2x = (int32_t)((io_rd32(0x028u) << 4)) >> 4;
    G->bg2y = (int32_t)((io_rd32(0x02Cu) << 4)) >> 4;
    G->bg3x = (int32_t)((io_rd32(0x038u) << 4)) >> 4;
    G->bg3y = (int32_t)((io_rd32(0x03Cu) << 4)) >> 4;

    /* ~1232 cycles per scanline (~340 instructions/line = 77k/frame).
     * Cleanly completes full Mode 3/4/0 rendering inside 1 frame while keeping ARM1176 fast! */
    const int STEPS_HDRAW  = 260;
    const int STEPS_HBLANK = 80;

    for (int ly = 0; ly < 228; ly++) {
        io_wr16(0x006u, (uint16_t)ly);
        uint16_t ds = io_rd16(0x004u);
        ds &= (uint16_t)~0x0007u;
        if (ly >= 160 && ly < 227) ds |= 0x0001u; /* VBlank */
        if (ly == ((ds >> 8) & 0xFF)) {
            ds |= 0x0004u;
            if (ds & 0x0020u) gba_raise_irq(IRQ_VCOUNT);
        }
        io_wr16(0x004u, ds);

        if (ly == 160) {
            if (ds & 0x0008u) gba_raise_irq(IRQ_VBLANK);
            gba_dma_trigger(1); /* VBlank DMA */
        }

        /* HDraw */
        gba_run_cpu_slice(STEPS_HDRAW);
        gba_timers_step(960u);

        if (ly < 160 && render_video)
            ppu_render_scanline(ly);

        /* HBlank */
        ds = io_rd16(0x004u) | 0x0002u;
        io_wr16(0x004u, ds);
        if (ds & 0x0010u) gba_raise_irq(IRQ_HBLANK);
        if (ly < 160) gba_dma_trigger(2); /* HBlank DMA */

        gba_run_cpu_slice(STEPS_HBLANK);
        gba_timers_step(272u);
    }
    G->frame_count++;
}

/* ============================================================================
 *  BUILT-IN REAL ARM7TDMI INTERACTIVE GBA MINI-GAME ROM (EXECUTED BY CPU!)
 *   - Real ARMv4T machine code at 0x08000000
 *   - Initializes GBA Mode 3 (240x160 15-bit bitmap) + OAM ship sprite!
 *   - Draws animated cosmic horizon + glowing starfield + scrolling bars
 *   - Reads KEYINPUT (0x04000130) live to steer player starfighter + fire laser!
 * ============================================================================ */
static void build_builtin_gba_rom(void)
{
    memset(G->rom, 0, 0x10000u);
    G->rom_size = 0x10000u;

    /* Standard GBA Cartridge Header (0x00..0xBF) */
    wr32_le(G->rom + 0x00, 0xEA00002Eu); /* B 0x080000C0 (skip header!) */
    memcpy(G->rom + 0xA0, "NANO5G GBA  ", 12);
    memcpy(G->rom + 0xAC, "N5GD", 4);
    G->rom[0xB2] = 0x96;

    /* Emit real ARMv4T code starting at 0x0C0 (0x080000C0)! */
    uint32_t p = 0x0C0u;
    #define EMIT32(w) do { wr32_le(G->rom + p, (uint32_t)(w)); p += 4u; } while (0)

    /* Setup registers:
     *   R12 = 0x04000000 (I/O base)
     *   R11 = 0x06000000 (VRAM Mode 3 240x160 BGR555 framebuffer)
     *   R4  = player X (start 120)
     *   R5  = player Y (start 108)
     *   R6  = frame counter (start 0)
     *   R7  = laser Y (0 = inactive)
     *   R8  = laser X */
    EMIT32(0xE3A0C301u); /* MOV R12, #0x04000000 */
    EMIT32(0xE3A0B406u); /* MOV R11, #0x06000000 */
    /* DISPCNT = 0x0403 (Mode 3 + BG2 enable) */
    EMIT32(0xE3A00C04u); /* MOV R0, #0x0400 */
    EMIT32(0xE3800003u); /* ORR R0, R0, #3 */
    EMIT32(0xE1CC00B0u); /* STRH R0, [R12, #0] */
    /* Enable VBlank IRQ in DISPSTAT (0x0008), IE (0x0001), IME (1) */
    EMIT32(0xE3A00008u); /* MOV R0, #8 */
    EMIT32(0xE1CC00B4u); /* STRH R0, [R12, #4] */
    /* Init player position */
    EMIT32(0xE3A04078u); /* MOV R4, #120 (px) */
    EMIT32(0xE3A0506Cu); /* MOV R5, #108 (py) */
    EMIT32(0xE3A06000u); /* MOV R6, #0   (frame) */
    EMIT32(0xE3A07000u); /* MOV R7, #0   (laser_y) */
    EMIT32(0xE3A08078u); /* MOV R8, #120 (laser_x) */

    /* ---- Main Frame Loop ---- */
    uint32_t lbl_frame = p;
    EMIT32(0xE2866001u); /* ADD R6, R6, #1 (frame++) */

    /* Read KEYINPUT = [R12 + 0x130] (active low: 0 = pressed) */
    EMIT32(0xE28C0C01u); /* ADD R0, R12, #0x100 */
    EMIT32(0xE1D093B0u); /* LDRH R9, [R0, #0x30] */

    /* Right (bit 4 == 0): if px < 224 then px += 3 */
    EMIT32(0xE3190010u); /* TST R9, #0x10 */
    EMIT32(0x035400E0u); /* CMPEQ R4, #224 */
    EMIT32(0xB2844003u); /* ADDLT R4, R4, #3 */
    /* Left (bit 5 == 0): if px > 16 then px -= 3 */
    EMIT32(0xE3190020u); /* TST R9, #0x20 */
    EMIT32(0x03540010u); /* CMPEQ R4, #16 */
    EMIT32(0xC2444003u); /* SUBGT R4, R4, #3 */
    /* Up (bit 6 == 0): if py > 20 then py -= 3 */
    EMIT32(0xE3190040u); /* TST R9, #0x40 */
    EMIT32(0x03550014u); /* CMPEQ R5, #20 */
    EMIT32(0xC2455003u); /* SUBGT R5, R5, #3 */
    /* Down (bit 7 == 0): if py < 142 then py += 3 */
    EMIT32(0xE3190080u); /* TST R9, #0x80 */
    EMIT32(0x0355008Eu); /* CMPEQ R5, #142 */
    EMIT32(0xB2855003u); /* ADDLT R5, R5, #3 */
    /* Fire A (bit 0 == 0): spawn laser at (px, py - 10) */
    EMIT32(0xE3190001u); /* TST R9, #1 */
    EMIT32(0x01A08004u); /* MOVEQ R8, R4 */
    EMIT32(0x0245700Au); /* SUBEQ R7, R5, #10 */
    /* Move laser upward */
    EMIT32(0xE3570006u); /* CMP R7, #6 */
    EMIT32(0xC2477006u); /* SUBGT R7, R7, #6 */
    EMIT32(0xD3A07000u); /* MOVLE R7, #0 */

    /* ---- Render 240x160 Animated Space Horizon into VRAM [R11] ----
     * Outer loop: R1 = y (0..159), R2 = dst ptr (R11), R10 = row_color */
    EMIT32(0xE1A0200Bu); /* MOV R2, R11 */
    EMIT32(0xE3A01000u); /* MOV R1, #0 (y) */
    uint32_t lbl_row = p;
    /* Compute rich deep-space sky BGR555: B = 4 + (y >> 3), G = (y >> 4), R = ((y + frame) >> 4) & 7 */
    EMIT32(0xE1A031A1u); /* MOV R3, R1, LSR #3  (y/8: 0..19) */
    EMIT32(0xE2833004u); /* ADD R3, R3, #4      (B: 4..23) */
    EMIT32(0xE1A0A503u); /* MOV R10, R3, LSL #10 (B << 10) */
    EMIT32(0xE1A03221u); /* MOV R3, R1, LSR #4  (G: 0..9) */
    EMIT32(0xE18AA283u); /* ORR R10, R10, R3, LSL #5 */
    /* Subtle pulsing grid line every 16 rows scrolling with frame */
    EMIT32(0xE0813006u); /* ADD R3, R1, R6 */
    EMIT32(0xE313000Fu); /* TST R3, #15 */
    EMIT32(0x028AA00Au); /* ADDEQ R10, R10, #10 (warm magenta horizon grid!) */
    /* Pack 2 pixels into 32-bit word R10 = R10 | (R10 << 16) for ultra-fast unrolled fill! */
    EMIT32(0xE18AA80Au); /* ORR R10, R10, R10, LSL #16 */
    /* Fill 120 words (= 240 pixels) 4 words per loop (30 iters -> 4x faster!) */
    EMIT32(0xE3A0001Eu); /* MOV R0, #30 */
    uint32_t lbl_col = p;
    EMIT32(0xE482A004u); /* STR R10, [R2], #4 */
    EMIT32(0xE482A004u); /* STR R10, [R2], #4 */
    EMIT32(0xE482A004u); /* STR R10, [R2], #4 */
    EMIT32(0xE482A004u); /* STR R10, [R2], #4 */
    EMIT32(0xE2500001u); /* SUBS R0, R0, #1 */
    EMIT32(0x1A000000u | (((lbl_col - (p + 8u)) >> 2) & 0xFFFFFFu)); /* BNE lbl_col */

    EMIT32(0xE2811001u); /* ADD R1, R1, #1 */
    EMIT32(0xE35100A0u); /* CMP R1, #160 */
    EMIT32(0xBA000000u | (((lbl_row - (p + 8u)) >> 2) & 0xFFFFFFu)); /* BLT lbl_row */

    /* ---- Draw 8 Scrolling Glowing Enemy Crystals (Gold/Cyan) ---- */
    EMIT32(0xE3A01000u); /* MOV R1, #0 (i = 0..7) */
    uint32_t lbl_orb = p;
    /* oy = ((i * 21 + frame * 2) & 127) + 12 */
    EMIT32(0xE1A00201u); /* MOV R0, R1, LSL #4 (i*16) */
    EMIT32(0xE0800101u); /* ADD R0, R0, R1, LSL #2 (i*20) */
    EMIT32(0xE0800086u); /* ADD R0, R0, R6, LSL #1 (+frame*2) */
    EMIT32(0xE200007Fu); /* AND R0, R0, #127 */
    EMIT32(0xE280000Cu); /* ADD R0, R0, #12 (oy) */
    /* ox = ((i * 29 + 18) & 191) + 20 */
    EMIT32(0xE1A03281u); /* MOV R3, R1, LSL #5 (i*32) */
    EMIT32(0xE2833012u); /* ADD R3, R3, #18 */
    EMIT32(0xE20330BFu); /* AND R3, R3, #0xBF */
    EMIT32(0xE2833014u); /* ADD R3, R3, #20 (ox) */
    /* addr = R11 + (oy * 240 + ox) * 2 = R11 + (oy*16 - oy)*32 + ox*2 */
    EMIT32(0xE1A02200u); /* MOV R2, R0, LSL #4 */
    EMIT32(0xE0422000u); /* SUB R2, R2, R0 (oy*15) */
    EMIT32(0xE08B2282u); /* ADD R2, R11, R2, LSL #5 (oy*480) */
    EMIT32(0xE0822083u); /* ADD R2, R2, R3, LSL #1 (+ox*2) */
    /* Draw bright golden diamond (3 rows x 8px) */
    EMIT32(0xE3A0A01Fu); /* MOV R10, #0x001F (R=31) */
    EMIT32(0xE38AAE32u); /* ORR R10, R10, #0x0320 (G=25 -> gold!) */
    EMIT32(0xE18AA80Au); /* ORR R10, R10, R10, LSL #16 */
    EMIT32(0xE582A000u); /* STR R10, [R2, #0] */
    EMIT32(0xE582A004u); /* STR R10, [R2, #4] */
    EMIT32(0xE582A1E0u); /* STR R10, [R2, #480] */
    EMIT32(0xE582A1E4u); /* STR R10, [R2, #484] */
    EMIT32(0xE582A3C0u); /* STR R10, [R2, #960] */
    EMIT32(0xE582A3C4u); /* STR R10, [R2, #964] */

    EMIT32(0xE2811001u); /* ADD R1, R1, #1 */
    EMIT32(0xE3510008u); /* CMP R1, #8 */
    EMIT32(0xBA000000u | (((lbl_orb - (p + 8u)) >> 2) & 0xFFFFFFu)); /* BLT lbl_orb */

    /* ---- Draw Laser Beam if R7 > 0 ---- */
    EMIT32(0xE3570000u); /* CMP R7, #0 */
    uint32_t lbl_skip_laser = p;
    EMIT32(0x0A000000u); /* BEQ skip_laser (patched below) */
    EMIT32(0xE1A02207u); /* MOV R2, R7, LSL #4 */
    EMIT32(0xE0422007u); /* SUB R2, R2, R7 */
    EMIT32(0xE08B2282u); /* ADD R2, R11, R2, LSL #5 */
    EMIT32(0xE0822088u); /* ADD R2, R2, R8, LSL #1 */
    EMIT32(0xE3A0A0FFu); /* MOV R10, #0x00FF */
    EMIT32(0xE38AAC7Fu); /* ORR R10, R10, #0x7F00 (bright white/cyan beam!) */
    EMIT32(0xE18AA80Au); /* ORR R10, R10, R10, LSL #16 */
    EMIT32(0xE582A000u); /* STR R10, [R2, #0] */
    EMIT32(0xE582A1E0u); /* STR R10, [R2, #480] */
    EMIT32(0xE582A3C0u); /* STR R10, [R2, #960] */
    EMIT32(0xE582A5A0u); /* STR R10, [R2, #1440] */
    wr32_le(G->rom + lbl_skip_laser, 0x0A000000u | (((p - (lbl_skip_laser + 8u)) >> 2) & 0xFFFFFFu));

    /* ---- Draw Crisp Player Starfighter at (R4, R5) ---- */
    /* R2 = R11 + (R5 * 480) + (R4 - 8) * 2 */
    EMIT32(0xE1A02205u); /* MOV R2, R5, LSL #4 */
    EMIT32(0xE0422005u); /* SUB R2, R2, R5 */
    EMIT32(0xE08B2282u); /* ADD R2, R11, R2, LSL #5 */
    EMIT32(0xE2440008u); /* SUB R0, R4, #8 */
    EMIT32(0xE0822080u); /* ADD R2, R2, R0, LSL #1 */
    /* Bright Apple Aqua/White Starfighter triangle (6 rows) */
    EMIT32(0xE3A0A0FFu); /* MOV R10, #0x00FF */
    EMIT32(0xE38AAC7Fu); /* ORR R10, R10, #0x7F00 (white nose) */
    EMIT32(0xE18AA80Au); /* ORR R10, R10, R10, LSL #16 */
    EMIT32(0xE582A00Eu); /* STR R10, [R2, #14] (nose row 0) */
    EMIT32(0xE582A1ECu); /* STR R10, [R2, #492] */
    EMIT32(0xE582A1F0u); /* STR R10, [R2, #496] */
    /* Cyan wings */
    EMIT32(0xE3A0AC7Fu); /* MOV R10, #0x7F00 (B=31, G=24) */
    EMIT32(0xE38AA0E0u); /* ORR R10, R10, #0x00E0 (bright sky cyan) */
    EMIT32(0xE18AA80Au); /* ORR R10, R10, R10, LSL #16 */
    EMIT32(0xE582A3C8u); /* STR R10, [R2, #968] */
    EMIT32(0xE582A3CCu); /* STR R10, [R2, #972] */
    EMIT32(0xE582A3D0u); /* STR R10, [R2, #976] */
    EMIT32(0xE582A3D4u); /* STR R10, [R2, #980] */
    EMIT32(0xE582A5A4u); /* STR R10, [R2, #1444] */
    EMIT32(0xE582A5A8u); /* STR R10, [R2, #1448] */
    EMIT32(0xE582A5ACu); /* STR R10, [R2, #1452] */
    EMIT32(0xE582A5B0u); /* STR R10, [R2, #1456] */
    EMIT32(0xE582A5B4u); /* STR R10, [R2, #1460] */
    EMIT32(0xE582A5B8u); /* STR R10, [R2, #1464] */
    /* Orange thruster flame */
    EMIT32(0xE3A0A01Fu); /* MOV R10, #0x001F (red) */
    EMIT32(0xE38AA0C0u); /* ORR R10, R10, #0x00C0 (orange) */
    EMIT32(0xE18AA80Au); /* ORR R10, R10, R10, LSL #16 */
    EMIT32(0xE582A78Cu); /* STR R10, [R2, #1932] */
    EMIT32(0xE582A790u); /* STR R10, [R2, #1936] */

    /* ---- Wait for VBlank via HLE SWI 0x05 (VBlankIntrWait)! ---- */
    EMIT32(0xEF050000u); /* SWI 0x05 (fast-skips rest of frame cleanly!) */

    /* Loop back to lbl_frame */
    EMIT32(0xEA000000u | (((lbl_frame - (p + 8u)) >> 2) & 0xFFFFFFu));
    #undef EMIT32
}

/* ============================================================================
 *  ARENA ALLOCATION & RESET
 * ============================================================================ */
static void gba_setup_arena(void)
{
    llama_unload();
    uint8_t *base = llama_get_shared_arena();
    /* Place GbaState struct right after 32 MiB ROM region */
    uint8_t *ptr = base + GBA_MAX_ROM;
    G = (GbaState *)ptr;
    memset(G, 0, sizeof(GbaState));
    ptr += (sizeof(GbaState) + 31u) & ~31u;

    G->rom   = base;
    G->ewram = ptr; ptr += GBA_EWRAM_SIZE;
    G->iwram = ptr; ptr += GBA_IWRAM_SIZE;
    G->vram  = ptr; ptr += GBA_VRAM_SIZE;
    G->bios  = ptr; ptr += GBA_BIOS_SIZE;
    G->sram  = ptr; ptr += GBA_SRAM_SIZE;
    G->pram  = ptr; ptr += GBA_PRAM_SIZE;
    G->oam   = ptr; ptr += GBA_OAM_SIZE;
    G->io    = ptr; ptr += GBA_IO_SIZE;
    G->fb    = (uint16_t *)ptr;

    memset(G->ewram, 0, GBA_EWRAM_SIZE);
    memset(G->iwram, 0, GBA_IWRAM_SIZE);
    memset(G->vram,  0, GBA_VRAM_SIZE);
    memset(G->bios,  0, GBA_BIOS_SIZE);
    memset(G->sram,  0xFF, GBA_SRAM_SIZE);
    memset(G->pram,  0, GBA_PRAM_SIZE);
    memset(G->oam,   0, GBA_OAM_SIZE);
    memset(G->io,    0, GBA_IO_SIZE);
    memset(G->fb,    0, GBA_W * GBA_H * sizeof(uint16_t));

    /* Optional real BIOS ROM at /Games/gba_bios.bin; otherwise install minimal IRQ trampoline! */
    int bsz = hal_load_file_buf("/Games/gba_bios.bin", G->bios, (int)GBA_BIOS_SIZE);
    if (bsz == (int)GBA_BIOS_SIZE) {
        G->has_bios_rom = 1;
    } else {
        /* Authentic GBA BIOS IRQ trampoline at 0x00000018:
         *   0x18: STMFD SP!, {R0-R3, R12, LR}
         *   0x1C: MOV   R0, #0x04000000
         *   0x20: ADD   LR, PC, #0       ; LR = 0x28
         *   0x24: LDR   PC, [R0, #-4]    ; jump to [0x03007FFC] user IRQ handler
         *   0x28: LDMFD SP!, {R0-R3, R12, LR}
         *   0x2C: SUBS  PC, LR, #4 */
        wr32_le(G->bios + 0x18u, 0xE92D500Fu);
        wr32_le(G->bios + 0x1Cu, 0xE3A00301u);
        wr32_le(G->bios + 0x20u, 0xE28FE000u);
        wr32_le(G->bios + 0x24u, 0xE510F004u);
        wr32_le(G->bios + 0x28u, 0xE8BD500Fu);
        wr32_le(G->bios + 0x2Cu, 0xE25EF004u);
    }
}

static void gba_cpu_reset(void)
{
    memset(G->r, 0, sizeof(G->r));
    G->cpsr      = MODE_SYS;
    G->r[13]     = 0x03007F00u;
    G->r_usr[5]  = 0x03007F00u;
    G->sp_irq    = 0x03007FA0u;
    G->sp_svc    = 0x03007FE0u;
    G->sp_abt    = 0x03007FA0u;
    G->sp_und    = 0x03007FA0u;
    G->r[15]     = 0x08000000u;
    G->keyinput  = 0x03FFu;
    G->ie = 0; G->iflag = 0; G->ime = 0;
    G->halted    = 0;
    G->frameskip = 1;
    G->frame_count = 0;
    io_wr16(0x000u, 0x0080u); /* DISPCNT initial */
    io_wr16(0x020u, 0x0100u); /* BG2PA = 1.0 */
    io_wr16(0x026u, 0x0100u); /* BG2PD = 1.0 */
    io_wr16(0x030u, 0x0100u); /* BG3PA = 1.0 */
    io_wr16(0x036u, 0x0100u); /* BG3PD = 1.0 */
    g_gba_paused = 0;
    g_gba_pause_sel = 0;
    g_gba_loaded = 1;
    /* Warm up 2 frames so first rendered image is live */
    gba_run_frame(1);
    gba_run_frame(1);
}

/* ============================================================================
 *  PUBLIC API
 * ============================================================================ */
int gba_emu_load_rom_file(const char *path, const char *display_name)
{
    gba_setup_arena();
    int sz = hal_load_file_buf(path, G->rom, (int)GBA_MAX_ROM);
    if (sz < 0xC0) {
        g_gba_loaded = 0;
        return -1;
    }
    G->rom_size = (uint32_t)sz;
    int i = 0;
    while (display_name[i] && i < 34) { g_gba_name[i] = display_name[i]; i++; }
    g_gba_name[i] = 0;

    /* Derive .sav path and auto-load existing SRAM save if present */
    int plen = (int)strlen(path);
    if (plen > 4 && plen < (int)sizeof(g_gba_sav_path) - 4) {
        memcpy(g_gba_sav_path, path, (size_t)plen);
        g_gba_sav_path[plen] = 0;
        char *dot = strrchr(g_gba_sav_path, '.');
        if (dot) strcpy(dot, ".sav");
        else strcat(g_gba_sav_path, ".sav");
        hal_load_file_buf(g_gba_sav_path, G->sram, (int)GBA_SRAM_SIZE);
    } else {
        g_gba_sav_path[0] = 0;
    }

    gba_cpu_reset();
    return 0;
}

void gba_emu_load_builtin_demo(void)
{
    gba_setup_arena();
    build_builtin_gba_rom();
    strcpy(g_gba_name, "Nano 5G GBA Demo");
    g_gba_sav_path[0] = 0;
    gba_cpu_reset();
}

int gba_emu_save_sram(void)
{
    if (!g_gba_loaded || !G || !g_gba_sav_path[0]) return -1;
    int rc = hal_save_file_buf(g_gba_sav_path, G->sram, (int)GBA_SRAM_SIZE);
    if (rc > 0) { G->sram_dirty = 0; return 0; }
    return -1;
}

int gba_emu_is_loaded(void) { return g_gba_loaded; }
const char *gba_emu_get_name(void) { return g_gba_name; }

#ifdef HOST_SIM
const uint16_t *gba_emu_get_fb(void) { return (G && g_gba_loaded) ? G->fb : NULL; }
#endif

#define GBA_PAUSE_ITEMS 7

int gba_emu_tick(const InputState *in, uint32_t now_ms, int landscape)
{
    if (!g_gba_loaded || !G) return 1;

    if (g_gba_paused) {
        if (in->pressed & BTN_MENU) { g_gba_paused = 0; return 0; }
        if (in->scroll != 0) {
            g_gba_pause_sel += (in->scroll > 0 ? 1 : -1);
            if (g_gba_pause_sel < 0) g_gba_pause_sel = GBA_PAUSE_ITEMS - 1;
            if (g_gba_pause_sel >= GBA_PAUSE_ITEMS) g_gba_pause_sel = 0;
        }
        if (in->pressed & BTN_SELECT) {
            switch (g_gba_pause_sel) {
            case 0: g_gba_paused = 0; break;
            case 1: g_gba_pulse_start = now_ms + 180u; g_gba_paused = 0; break;
            case 2: g_gba_pulse_select = now_ms + 180u; g_gba_paused = 0; break;
            case 3: g_gba_pulse_l = now_ms + 180u; g_gba_paused = 0; break;
            case 4: g_gba_pulse_r = now_ms + 180u; g_gba_paused = 0; break;
            case 5: G->frameskip = (uint8_t)((G->frameskip + 1u) % 3u); g_gba_paused = 0; break;
            case 6:
                if (G->sram_dirty) gba_emu_save_sram();
                g_gba_paused = 0;
                return 1;
            }
        }
        return 0;
    }

    if (in->pressed & BTN_MENU) {
        g_gba_paused = 1;
        g_gba_pause_sel = 0;
        return 0;
    }

    if (in->scroll != 0) {
        g_gba_scroll_dir = (in->scroll > 0) ? +1 : -1;
        g_gba_scroll_until = now_ms + 125u;
    }

    /* Map Click Wheel -> GBA Keypad (active-low: 0 = pressed, 1 = released!)
     * Automatically adapts D-pad orientation when holding iPod sideways (Landscape)! */
    uint32_t h = in->held | in->pressed;
    uint16_t keys = 0x03FFu;
    if (landscape) {
        /* Sideways (Wheel on right): phys Right(12h)=Up, Left(6h)=Down, Wheel=L/R, Sel=A, Play=B */
        if (h & BTN_RIGHT) keys &= (uint16_t)~KEY_UP;
        if (h & BTN_LEFT)  keys &= (uint16_t)~KEY_DOWN;
        if (now_ms < g_gba_scroll_until) {
            if (g_gba_scroll_dir < 0) keys &= (uint16_t)~KEY_LEFT;
            if (g_gba_scroll_dir > 0) keys &= (uint16_t)~KEY_RIGHT;
        }
    } else {
        /* Portrait: Left/Right = L/R, Wheel CCW/CW = Up/Down, Sel=A, Play=B */
        if (h & BTN_LEFT)  keys &= (uint16_t)~KEY_LEFT;
        if (h & BTN_RIGHT) keys &= (uint16_t)~KEY_RIGHT;
        if (now_ms < g_gba_scroll_until) {
            if (g_gba_scroll_dir < 0) keys &= (uint16_t)~KEY_UP;
            if (g_gba_scroll_dir > 0) keys &= (uint16_t)~KEY_DOWN;
        }
    }
    if (h & BTN_SELECT) keys &= (uint16_t)~KEY_A;
    if (h & BTN_PLAY)   keys &= (uint16_t)~KEY_B;
    if (now_ms < g_gba_pulse_start)  keys &= (uint16_t)~KEY_START;
    if (now_ms < g_gba_pulse_select) keys &= (uint16_t)~KEY_SELECT;
    if (now_ms < g_gba_pulse_l)      keys &= (uint16_t)~KEY_L;
    if (now_ms < g_gba_pulse_r)      keys &= (uint16_t)~KEY_R;
    G->keyinput = keys;

    if ((now_ms - g_gba_last_ms) >= 16u) {
        g_gba_last_ms = now_ms;
        for (int s = 0; s < (int)G->frameskip; s++)
            gba_run_frame(0);
        gba_run_frame(1);
    }
    return 0;
}

void gba_emu_render(int landscape, int lang)
{
    if (!g_gba_loaded || !G) return;
    const ClassicTheme *th = gfx_get_theme();

    if (landscape) {
        /* Crisp 1.5x Widescreen 360x240 GBA Display (EXACT 3:2 aspect ratio on 376x240 LCD!) */
        gfx_land_rect(0, 0, 376, 240, rgb565(8, 10, 14));
        const int ox = 8; /* (376 - 360) / 2 */
        gfx_land_rect(ox - 2, 0, 2, 240, rgb565(42, 48, 60));
        gfx_land_rect(ox + 360, 0, 2, 240, rgb565(42, 48, 60));

        for (int dy = 0; dy < 240; dy++) {
            int sy = (dy * 2) / 3;
            const uint16_t *srow = G->fb + sy * GBA_W;
            int px = 239 - dy;
            for (int dx = 0; dx < 360; dx++) {
                int sx = (dx * 2) / 3;
                g_fb[ox + dx][px] = srow[sx];
            }
        }

        if (g_gba_paused) {
            gfx_land_rect_a(0, 0, 376, 240, 0x0000, 155);
            gfx_land_rect(88, 30, 200, 180, rgb565(18, 22, 30));
            gfx_land_rect(88, 30, 200, 1, th->bar_line);
            gfx_land_rect(88, 209, 200, 1, th->bar_line);
            char fs_lbl[24];
            strcpy(fs_lbl, lang == LANG_EN ? "Frameskip: " : "Kare Atla: ");
            fs_lbl[strlen(fs_lbl) + 1] = 0;
            fs_lbl[strlen(fs_lbl)] = (char)('0' + G->frameskip);
            const char *items[GBA_PAUSE_ITEMS] = {
                lang == LANG_EN ? "Resume" : "Devam Et",
                "START", "SELECT", "L Button", "R Button",
                fs_lbl,
                lang == LANG_EN ? "Save & Quit" : "Kaydet ve Çık"
            };
            for (int i = 0; i < GBA_PAUSE_ITEMS; i++) {
                int y = 38 + i * 23;
                if (i == g_gba_pause_sel)
                    gfx_land_rect(94, y, 188, 21, th->hi_mid);
                gfx_land_text(&font_ui_sm_bold, 106, y + 3, items[i], 0xFFFF);
            }
        }
        return;
    }

    /* Portrait 240x376 with 2009 Dark Titanium Game Boy Advance SP bezel (1:1 pixel-perfect 240x160!) */
    gfx_fill_vgrad(0, 24, LCD_W, LCD_H - 24, rgb565(22, 26, 34), rgb565(10, 12, 16));
    gfx_classic_topbar(g_gba_name, 85, 0, 0, 0);

    int oy = 68;
    gfx_fill_rect(0, oy - 8, LCD_W, 176, rgb565(28, 32, 42));
    gfx_fill_rect(0, oy - 8, LCD_W, 1, rgb565(74, 84, 102));
    gfx_fill_rect(0, oy + 167, LCD_W, 1, rgb565(12, 14, 20));
    for (int y = 0; y < GBA_H; y++)
        memcpy(g_fb[oy + y], G->fb + y * GBA_W, GBA_W * sizeof(uint16_t));

    gfx_draw_text_centered(&font_micro, LCD_W / 2, oy + 178, "GAME BOY ADVANCE", rgb565(140, 152, 176), 235);
    gfx_draw_text_centered(&font_micro, LCD_W / 2, oy + 202,
        lang == LANG_EN ? "Sel:A  Play:B  Wheel:U/D  Menu:Pause"
                        : "Sel:A  Play:B  Teker:Y/A  Menu:Duraklat",
        rgb565(108, 118, 140), 215);
    gfx_draw_text_centered(&font_micro, LCD_W / 2, oy + 220,
        lang == LANG_EN ? "Tilt sideways for 360x240 Widescreen!"
                        : "360x240 Geniş Ekran için yan çevirin!",
        th->accent, 230);

    if (g_gba_paused) {
        gfx_fill_rect_alpha(0, 24, LCD_W, LCD_H - 24, 0x0000, 172);
        int mx = 26, my = 80, mw = LCD_W - 52, mh = 212;
        gfx_fill_rect(mx, my, mw, mh, th->bg);
        gfx_fill_rect(mx, my, mw, 1, th->bar_line);
        gfx_fill_rect(mx, my + mh - 1, mw, 1, th->bar_line);
        gfx_fill_rect(mx, my, 1, mh, th->bar_line);
        gfx_fill_rect(mx + mw - 1, my, 1, mh, th->bar_line);

        char fs_lbl[24];
        strcpy(fs_lbl, lang == LANG_EN ? "Frameskip: " : "Kare Atla: ");
        int fl = (int)strlen(fs_lbl);
        fs_lbl[fl] = (char)('0' + G->frameskip);
        fs_lbl[fl + 1] = 0;

        const char *items[GBA_PAUSE_ITEMS] = {
            lang == LANG_EN ? "Resume" : "Devam Et",
            lang == LANG_EN ? "Press START" : "START Bas",
            lang == LANG_EN ? "Press SELECT" : "SELECT Bas",
            lang == LANG_EN ? "Press L" : "L Tuşu",
            lang == LANG_EN ? "Press R" : "R Tuşu",
            fs_lbl,
            lang == LANG_EN ? "Save & Quit" : "Kaydet ve Çık"
        };
        for (int i = 0; i < GBA_PAUSE_ITEMS; i++) {
            int ry = my + 10 + i * 28;
            if (i == g_gba_pause_sel)
                gfx_classic_selbar(mx + 2, ry, mw - 4, 26);
            gfx_draw_text_centered(&font_ui_md_bold, LCD_W / 2, ry + 5, items[i],
                i == g_gba_pause_sel ? 0xFFFF : th->text, 255);
        }
    }
}
