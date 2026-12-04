#include "gb_emu.h"
#include "gfx.h"
#include "llama_n5g.h"
#include <string.h>

#ifndef HOST_SIM
/* Freestanding abort stub required by peanut_gb.h */
void abort(void) { for (;;) hal_udelay(100000); }
#endif

#define ENABLE_SOUND 0
#define ENABLE_LCD   1
#define PEANUT_GB_IS_LITTLE_ENDIAN 1
#define PEANUT_GB_HIGH_LCD_ACCURACY 0
#define PEANUT_GB_12_COLOUR 1
#include "peanut_gb.h"

/* Up to 2 MiB GB ROM shares the 59 MiB SDRAM arena (frees 2 MiB static BSS for SmolLM2-135M!) */
#define GB_MAX_ROM (2 * 1024 * 1024)
#define GB_MAX_RAM (32 * 1024)

static uint8_t *g_gb_rom = NULL;
static uint8_t  g_gb_ram[GB_MAX_RAM] __attribute__((aligned(32)));
static uint32_t g_gb_rom_size = 0;
static int      g_gb_loaded = 0;
static int      g_gb_error = 0;
static int      g_gb_paused = 0;
static int      g_gb_pause_sel = 0;
static int      g_gb_palette = 0; /* 0=DMG Green, 1=Pocket Silver, 2=GBC Vivid */
static char     g_gb_name[36] = "Game Boy";
static uint32_t g_gb_last_ms = 0;
static uint32_t g_gb_scroll_dir_until = 0;
static int      g_gb_scroll_dir = 0; /* -1=Up, +1=Down */
static uint32_t g_gb_pulse_start_until = 0;
static uint32_t g_gb_pulse_select_until = 0;

static struct gb_s g_gb;
static uint8_t g_gb_fb[144][160];

/* 3 classic authentic Game Boy palettes (BG, OBJ0, OBJ1 x 4 shades) */
static const uint16_t PAL_DMG[3][4] = {
    { 0x9DE2, 0x8D62, 0x3326, 0x09C2 }, /* Classic 1989 DMG olive green */
    { 0x9DE2, 0x8D62, 0x3326, 0x09C2 },
    { 0x9DE2, 0x8D62, 0x3326, 0x09C2 },
};
static const uint16_t PAL_POCKET[3][4] = {
    { 0xDEDB, 0xAD55, 0x5AEB, 0x18E3 }, /* Crisp Game Boy Pocket silver */
    { 0xDEDB, 0xAD55, 0x5AEB, 0x18E3 },
    { 0xDEDB, 0xAD55, 0x5AEB, 0x18E3 },
};
static const uint16_t PAL_COLOR[3][4] = {
    { 0xFFFF, 0x7E5F, 0x2B97, 0x0843 }, /* Super Game Boy / GBC blue-white BG */
    { 0xFFFF, 0xFD20, 0xC800, 0x3000 }, /* Warm orange/red sprites */
    { 0xFFFF, 0x87F0, 0x05A6, 0x0182 }, /* Emerald green sprites */
};

static uint8_t cb_rom_read(struct gb_s *gb, const uint_fast32_t addr)
{
    (void)gb;
    if (addr < g_gb_rom_size) return g_gb_rom[addr];
    return 0xFF;
}

static uint8_t cb_ram_read(struct gb_s *gb, const uint_fast32_t addr)
{
    (void)gb;
    return g_gb_ram[addr & (GB_MAX_RAM - 1)];
}

static void cb_ram_write(struct gb_s *gb, const uint_fast32_t addr, const uint8_t val)
{
    (void)gb;
    g_gb_ram[addr & (GB_MAX_RAM - 1)] = val;
}

static void cb_error(struct gb_s *gb, const enum gb_error_e err, const uint16_t val)
{
    (void)gb; (void)err; (void)val;
    g_gb_error = 1;
}

static void cb_lcd_draw_line(struct gb_s *gb, const uint8_t *pixels, const uint_fast8_t line)
{
    (void)gb;
    if (line < 144)
        memcpy(g_gb_fb[line], pixels, 160);
}

/* Build a minimal 32 KiB valid, real GBZ80 playable cartridge in RAM!
 * Runs on real Peanut-GB CPU + PPU: interactive bouncing Game Boy tile sprite
 * controlled by D-Pad / Click Wheel + smooth scrolling checker background! */
static void build_builtin_gb_rom(void)
{
    memset(g_gb_rom, 0x00, 32768);
    g_gb_rom_size = 32768;

    /* 0x0100: Entry point -> JP 0x0150 */
    g_gb_rom[0x0100] = 0x00; /* NOP */
    g_gb_rom[0x0101] = 0xC3; /* JP 0x0150 */
    g_gb_rom[0x0102] = 0x50;
    g_gb_rom[0x0103] = 0x01;

    /* Official Nintendo logo bytes required for valid header */
    static const uint8_t NLOGO[48] = {
        0xCE,0xED,0x66,0x66,0xCC,0x0D,0x00,0x0B,0x03,0x73,0x00,0x83,0x00,0x0C,0x00,0x0D,
        0x00,0x08,0x11,0x1F,0x88,0x89,0x00,0x0E,0xDC,0xCC,0x6E,0xE6,0xDD,0xDD,0xD9,0x99,
        0xBB,0xBB,0x67,0x63,0x6E,0x0E,0xEC,0xCC,0xDD,0xDC,0x99,0x9F,0xBB,0xB9,0x33,0x3E
    };
    memcpy(&g_gb_rom[0x0104], NLOGO, 48);
    memcpy(&g_gb_rom[0x0134], "NANO5G DEMO", 11);
    g_gb_rom[0x0147] = 0x00; /* ROM ONLY */
    g_gb_rom[0x0148] = 0x00; /* 32 KiB */
    g_gb_rom[0x0149] = 0x00; /* No RAM */
    /* Header checksum 0x014D */
    uint8_t chk = 0;
    for (int i = 0x0134; i <= 0x014C; i++) chk = (uint8_t)(chk - g_gb_rom[i] - 1);
    g_gb_rom[0x014D] = chk;

    /* Hand-assembled GBZ80 program at 0x0150:
     * Sets BGP=0xE4, OBP0=0xE4, loads 3 crisp tiles into VRAM 0x8000,
     * fills BG tilemap 0x9800 with retro brick/checker pattern,
     * then loops every VBlank reading joypad (0xFF00) to move sprite + scroll BG! */
    int p = 0x0150;
    #define EMIT(b) do { uint8_t _v = (uint8_t)(b); g_gb_rom[p++] = _v; } while (0)
    EMIT(0xF3);                   /* DI */
    /* Wait for VBlank (LY >= 144) before disabling LCD */
    int lbl_wait1 = p;
    EMIT(0xF0); EMIT(0x44);       /* LDH A,(0x44) LY */
    EMIT(0xFE); EMIT(144);        /* CP 144 */
    EMIT(0x38); EMIT((uint8_t)(lbl_wait1 - (p + 1))); /* JR C, lbl_wait1 */
    EMIT(0xAF);                   /* XOR A */
    EMIT(0xE0); EMIT(0x40);       /* LDH (0x40),A  LCDC=0 */

    /* Copy 48 bytes (3 tiles) from 0x0200 -> VRAM 0x8000 */
    EMIT(0x21); EMIT(0x00); EMIT(0x02); /* LD HL,0x0200 */
    EMIT(0x11); EMIT(0x00); EMIT(0x80); /* LD DE,0x8000 */
    EMIT(0x06); EMIT(48);               /* LD B,48 */
    int lbl_cp = p;
    EMIT(0x2A);                   /* LD A,(HL+) */
    EMIT(0x12);                   /* LD (DE),A */
    EMIT(0x13);                   /* INC DE */
    EMIT(0x05);                   /* DEC B */
    EMIT(0x20); EMIT((uint8_t)(lbl_cp - (p + 1))); /* JR NZ, lbl_cp */

    /* Fill BG map 0x9800..0x9BFF with tile 1 / tile 2 checkerboard */
    EMIT(0x21); EMIT(0x00); EMIT(0x98); /* LD HL,0x9800 */
    EMIT(0x01); EMIT(0x00); EMIT(0x04); /* LD BC,1024 */
    int lbl_bg = p;
    EMIT(0x7D);                   /* LD A,L */
    EMIT(0xAB);                   /* XOR E? no -> XOR H */
    g_gb_rom[p - 1] = 0xAC;       /* XOR H */
    EMIT(0xE6); EMIT(0x01);       /* AND 1 */
    EMIT(0x3C);                   /* INC A (tile 1 or 2) */
    EMIT(0x22);                   /* LD (HL+),A */
    EMIT(0x0B);                   /* DEC BC */
    EMIT(0x78);                   /* LD A,B */
    EMIT(0xB1);                   /* OR C */
    EMIT(0x20); EMIT((uint8_t)(lbl_bg - (p + 1))); /* JR NZ, lbl_bg */

    /* Clear OAM 0xFE00..0xFE9F */
    EMIT(0x21); EMIT(0x00); EMIT(0xFE);
    EMIT(0x06); EMIT(160);
    EMIT(0xAF);
    int lbl_oam = p;
    EMIT(0x22); EMIT(0x05);
    EMIT(0x20); EMIT((uint8_t)(lbl_oam - (p + 1)));

    /* Init sprite 0 at (80, 72), tile 0 */
    EMIT(0x3E); EMIT(76);  EMIT(0xEA); EMIT(0x00); EMIT(0xC0); /* WRAM C000 = Y */
    EMIT(0x3E); EMIT(84);  EMIT(0xEA); EMIT(0x01); EMIT(0xC0); /* WRAM C001 = X */
    EMIT(0x3E); EMIT(0xE4); EMIT(0xE0); EMIT(0x47); /* BGP = 0xE4 */
    EMIT(0xE0); EMIT(0x48);                         /* OBP0 = 0xE4 */
    EMIT(0x3E); EMIT(0x93); EMIT(0xE0); EMIT(0x40); /* LCDC: ON + BG + OBJ + 0x8000 tiles */

    /* Main loop: wait VBlank -> scroll BG slightly -> read D-Pad -> move sprite! */
    int lbl_loop = p;
    int lbl_wv = p;
    EMIT(0xF0); EMIT(0x44); EMIT(0xFE); EMIT(144);
    EMIT(0x38); EMIT((uint8_t)(lbl_wv - (p + 1)));

    /* Scroll SCX += 1 every 2 frames */
    EMIT(0xF0); EMIT(0x43); EMIT(0x3C); EMIT(0xE0); EMIT(0x43);

    /* Read D-Pad: write 0x20 to 0xFF00, read 0xFF00 (active low: bit0=R,1=L,2=U,3=D) */
    EMIT(0x3E); EMIT(0x20); EMIT(0xE0); EMIT(0x00);
    EMIT(0xF0); EMIT(0x00); EMIT(0xF0); EMIT(0x00);
    EMIT(0x47); /* LD B,A */
    /* Right (bit 0 == 0) */
    EMIT(0xCB); EMIT(0x40); /* BIT 0,B */
    EMIT(0x20); EMIT(0x05);
    EMIT(0x21); EMIT(0x01); EMIT(0xC0); EMIT(0x34); EMIT(0x34); /* INC (C001) x2 */
    /* Left (bit 1 == 0) */
    EMIT(0xCB); EMIT(0x48); /* BIT 1,B */
    EMIT(0x20); EMIT(0x05);
    EMIT(0x21); EMIT(0x01); EMIT(0xC0); EMIT(0x35); EMIT(0x35); /* DEC (C001) x2 */
    /* Up (bit 2 == 0) */
    EMIT(0xCB); EMIT(0x50); /* BIT 2,B */
    EMIT(0x20); EMIT(0x05);
    EMIT(0x21); EMIT(0x00); EMIT(0xC0); EMIT(0x35); EMIT(0x35);
    /* Down (bit 3 == 0) */
    EMIT(0xCB); EMIT(0x58); /* BIT 3,B */
    EMIT(0x20); EMIT(0x05);
    EMIT(0x21); EMIT(0x00); EMIT(0xC0); EMIT(0x34); EMIT(0x34);

    /* Update OAM sprite 0 */
    EMIT(0xFA); EMIT(0x00); EMIT(0xC0); EMIT(0xEA); EMIT(0x00); EMIT(0xFE);
    EMIT(0xFA); EMIT(0x01); EMIT(0xC0); EMIT(0xEA); EMIT(0x01); EMIT(0xFE);
    EMIT(0xAF); EMIT(0xEA); EMIT(0x02); EMIT(0xFE); /* tile 0 */
    EMIT(0xEA); EMIT(0x03); EMIT(0xFE);             /* attrs 0 */

    /* Wait until LY < 144 */
    int lbl_wl = p;
    EMIT(0xF0); EMIT(0x44); EMIT(0xFE); EMIT(144);
    EMIT(0x30); EMIT((uint8_t)(lbl_wl - (p + 1)));
    EMIT(0x18); EMIT((uint8_t)(lbl_loop - (p + 1)));
    #undef EMIT

    /* Tile data at 0x0200 (3 x 16 bytes): Tile 0 = bold Game Boy smiley/ship sprite, Tile 1/2 = shaded retro blocks */
    static const uint8_t TILES[48] = {
        /* Tile 0: Sprite (8x8 ship/orb) */
        0x3C,0x3C, 0x7E,0x42, 0xFF,0xA5, 0xFF,0x81, 0xFF,0xA5, 0xFF,0x99, 0x7E,0x42, 0x3C,0x3C,
        /* Tile 1: Subtle light retro tile */
        0xFF,0x00, 0x80,0x00, 0x80,0x00, 0x80,0x00, 0x80,0x00, 0x80,0x00, 0x80,0x00, 0x80,0x00,
        /* Tile 2: Subtle mid shaded tile */
        0x00,0xFF, 0x00,0x81, 0x00,0x81, 0x00,0x99, 0x00,0x99, 0x00,0x81, 0x00,0x81, 0x00,0xFF,
    };
    memcpy(&g_gb_rom[0x0200], TILES, 48);
}

static void init_gb_core(void)
{
    memset(g_gb_ram, 0, sizeof(g_gb_ram));
    memset(g_gb_fb, 0, sizeof(g_gb_fb));
    g_gb_error = 0;
    g_gb_paused = 0;
    g_gb_pause_sel = 0;
    if (gb_init(&g_gb, cb_rom_read, cb_ram_read, cb_ram_write, cb_error, NULL) != GB_INIT_NO_ERROR) {
        g_gb_error = 1;
        g_gb_loaded = 0;
        return;
    }
    gb_init_lcd(&g_gb, cb_lcd_draw_line);
    g_gb_loaded = 1;
    /* Warm up 4 frames so VRAM init completes & first visible frame is drawn! */
    for (int i = 0; i < 4; i++)
        gb_run_frame(&g_gb);
}

int gb_emu_load_rom_file(const char *path, const char *display_name)
{
    llama_unload();
    g_gb_rom = llama_get_shared_arena();
    int sz = hal_load_file_buf(path, g_gb_rom, GB_MAX_ROM);
    if (sz < 0x8000) return -1;
    g_gb_rom_size = (uint32_t)sz;
    int i = 0;
    while (display_name[i] && i < 34) { g_gb_name[i] = display_name[i]; i++; }
    g_gb_name[i] = 0;
    init_gb_core();
    return g_gb_loaded ? 0 : -1;
}

void gb_emu_load_builtin_demo(void)
{
    llama_unload();
    g_gb_rom = llama_get_shared_arena();
    build_builtin_gb_rom();
    strcpy(g_gb_name, "Nano 5G GB Demo");
    init_gb_core();
}

int gb_emu_is_loaded(void) { return g_gb_loaded; }
const char *gb_emu_get_name(void) { return g_gb_name; }

#define GB_PAUSE_ITEMS 5

int gb_emu_tick(const InputState *in, uint32_t now_ms, int landscape)
{
    if (!g_gb_loaded) return 1;

    if (g_gb_paused) {
        if (in->pressed & BTN_MENU) { g_gb_paused = 0; return 0; }
        if (in->scroll != 0) {
            g_gb_pause_sel += (in->scroll > 0 ? 1 : -1);
            if (g_gb_pause_sel < 0) g_gb_pause_sel = GB_PAUSE_ITEMS - 1;
            if (g_gb_pause_sel >= GB_PAUSE_ITEMS) g_gb_pause_sel = 0;
        }
        if (in->pressed & BTN_SELECT) {
            switch (g_gb_pause_sel) {
            case 0: g_gb_paused = 0; break; /* Devam */
            case 1: g_gb_pulse_start_until = now_ms + 180u; g_gb_paused = 0; break; /* START */
            case 2: g_gb_pulse_select_until = now_ms + 180u; g_gb_paused = 0; break; /* SELECT */
            case 3: g_gb_palette = (g_gb_palette + 1) % 3; g_gb_paused = 0; break; /* Palet */
            case 4: g_gb_paused = 0; return 1; /* Çıkış */
            }
        }
        return 0;
    }

    if (in->pressed & BTN_MENU) {
        g_gb_paused = 1;
        g_gb_pause_sel = 0;
        return 0;
    }

    if (in->scroll != 0) {
        g_gb_scroll_dir = (in->scroll > 0) ? +1 : -1;
        g_gb_scroll_dir_until = now_ms + 125u;
    }

    /* Map Click Wheel -> Game Boy Joypad (active-low: 0 = pressed, 1 = released!)
     * Automatically adapts D-pad when holding iPod sideways (Landscape)! */
    uint32_t h = in->held | in->pressed;
    g_gb.direct.joypad = 0xFF;
    if (landscape) {
        if (h & BTN_RIGHT) g_gb.direct.joypad_bits.up   = 0;
        if (h & BTN_LEFT)  g_gb.direct.joypad_bits.down = 0;
        if (now_ms < g_gb_scroll_dir_until) {
            if (g_gb_scroll_dir < 0) g_gb.direct.joypad_bits.left  = 0;
            if (g_gb_scroll_dir > 0) g_gb.direct.joypad_bits.right = 0;
        }
    } else {
        if (h & BTN_LEFT)  g_gb.direct.joypad_bits.left  = 0;
        if (h & BTN_RIGHT) g_gb.direct.joypad_bits.right = 0;
        if (now_ms < g_gb_scroll_dir_until) {
            if (g_gb_scroll_dir < 0) g_gb.direct.joypad_bits.up   = 0;
            if (g_gb_scroll_dir > 0) g_gb.direct.joypad_bits.down = 0;
        }
    }
    if (h & BTN_SELECT) g_gb.direct.joypad_bits.a     = 0;
    if (h & BTN_PLAY)   g_gb.direct.joypad_bits.b     = 0;
    if (now_ms < g_gb_pulse_start_until)  g_gb.direct.joypad_bits.start  = 0;
    if (now_ms < g_gb_pulse_select_until) g_gb.direct.joypad_bits.select = 0;

    /* Run at ~30-60 FPS cleanly */
    if ((now_ms - g_gb_last_ms) >= 16u) {
        g_gb_last_ms = now_ms;
        if (!g_gb_error)
            gb_run_frame(&g_gb);
    }
    return 0;
}

static inline uint16_t gb_pixel_to_rgb565(uint8_t px)
{
    int shade = px & 0x03;
    int layer = (px >> 4) & 0x03;
    if (layer > 2) layer = 0;
    if (g_gb_palette == 0) return PAL_DMG[layer][shade];
    if (g_gb_palette == 1) return PAL_POCKET[layer][shade];
    return PAL_COLOR[layer][shade];
}

void gb_emu_render(int landscape, int lang)
{
    const ClassicTheme *th = gfx_get_theme();
    if (landscape) {
        /* Widescreen 376x240 Game Boy bezel! Scale 160x144 -> 240x216 centered */
        gfx_land_rect(0, 0, 376, 240, rgb565(12, 14, 18));
        int ox = (376 - 240) / 2, oy = (240 - 216) / 2;
        gfx_land_rect(ox - 4, oy - 4, 248, 224, rgb565(46, 52, 64));
        for (int dy = 0; dy < 216; dy++) {
            int sy = (dy * 144) / 216;
            const uint8_t *row = g_gb_fb[sy];
            for (int dx = 0; dx < 240; dx++) {
                int sx = (dx * 160) / 240;
                gfx_land_px(ox + dx, oy + dy, gb_pixel_to_rgb565(row[sx]));
            }
        }
        if (g_gb_paused) {
            gfx_land_rect(98, 56, 180, 128, rgb565(18, 22, 30));
            const char *items[GB_PAUSE_ITEMS] = {
                lang == LANG_EN ? "Resume" : "Devam Et",
                "START", "SELECT",
                lang == LANG_EN ? "Color Palette" : "Renk Paleti",
                lang == LANG_EN ? "Quit Game" : "Oyundan Çık"
            };
            for (int i = 0; i < GB_PAUSE_ITEMS; i++) {
                int y = 64 + i * 22;
                if (i == g_gb_pause_sel)
                    gfx_land_rect(104, y, 168, 20, th->hi_mid);
                gfx_land_text(&font_ui_sm_bold, 114, y + 3, items[i], 0xFFFF);
            }
        }
        return;
    }

    /* Portrait 240x376 with iconic retro dark metallic Game Boy shell! */
    gfx_fill_vgrad(0, 24, LCD_W, LCD_H - 24, rgb565(22, 26, 34), rgb565(10, 12, 16));
    gfx_classic_topbar(g_gb_name, 85, 0, 0, 0);

    /* Glossy dark bezel around crisp 1.5x scaled 240x216 GB display */
    int oy = 46;
    gfx_fill_rect(0, oy - 6, LCD_W, 228, rgb565(34, 38, 48));
    gfx_fill_rect(0, oy - 6, LCD_W, 1, rgb565(72, 80, 96));
    gfx_fill_rect(0, oy + 221, LCD_W, 1, rgb565(14, 16, 22));
    for (int dy = 0; dy < 216; dy++) {
        int sy = (dy * 144) / 216;
        const uint8_t *row = g_gb_fb[sy];
        for (int dx = 0; dx < 240; dx++) {
            int sx = (dx * 160) / 240;
            g_fb[oy + dy][dx] = gb_pixel_to_rgb565(row[sx]);
        }
    }

    /* Clean retro engraved legend under screen */
    gfx_draw_text_centered(&font_micro, LCD_W / 2, oy + 234, "DOT MATRIX GAME BOY", rgb565(132, 142, 162), 230);
    gfx_draw_text_centered(&font_micro, LCD_W / 2, oy + 254,
        lang == LANG_EN ? "Sel:A  Play:B  Wheel:U/D  Menu:Pause"
                        : "Sel:A  Play:B  Teker:Y/A  Menu:Duraklat",
        rgb565(104, 114, 134), 210);

    if (g_gb_paused) {
        gfx_fill_rect_alpha(0, 24, LCD_W, LCD_H - 24, 0x0000, 170);
        int mx = 28, my = 104, mw = LCD_W - 56, mh = 166;
        gfx_fill_rect(mx, my, mw, mh, th->bg);
        gfx_fill_rect(mx, my, mw, 1, th->bar_line);
        gfx_fill_rect(mx, my + mh - 1, mw, 1, th->bar_line);
        gfx_fill_rect(mx, my, 1, mh, th->bar_line);
        gfx_fill_rect(mx + mw - 1, my, 1, mh, th->bar_line);

        const char *items[GB_PAUSE_ITEMS] = {
            lang == LANG_EN ? "Resume" : "Devam Et",
            lang == LANG_EN ? "Press START" : "START Bas",
            lang == LANG_EN ? "Press SELECT" : "SELECT Bas",
            lang == LANG_EN ? "Switch Palette" : "Palet Değiştir",
            lang == LANG_EN ? "Quit Emulator" : "Emülatörden Çık"
        };
        for (int i = 0; i < GB_PAUSE_ITEMS; i++) {
            int ry = my + 12 + i * 28;
            if (i == g_gb_pause_sel)
                gfx_classic_selbar(mx + 2, ry, mw - 4, 26);
            gfx_draw_text_centered(&font_ui_md_bold, LCD_W / 2, ry + 5, items[i],
                i == g_gb_pause_sel ? 0xFFFF : th->text, 255);
        }
    }
}
