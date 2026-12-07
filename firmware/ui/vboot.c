#include "vboot.h"
#include "hal.h"
#include "gfx.h"
#include <string.h>

/* ============================================================================
 *  DARWIN / iBOOT STYLE VERBOSE BOOT CONSOLE FOR iPOD NANO 5G (240x376)
 *  Streams live S5L8730 hardware bring-up lines over PL080 LCD DMA (~3 ms/line)
 *  Hold Select (Center button) during boot to freeze & inspect the full log!
 * ============================================================================ */

#define VB_MAX_LINES 25
#define VB_LINE_LEN  44
#define VB_TOP_Y     34
#define VB_LINE_H    12

typedef struct {
    char     text[VB_LINE_LEN];
    uint16_t col;
    uint32_t ms;
} VbLine;

static VbLine   g_vb_lines[VB_MAX_LINES];
static int      g_vb_count   = 0;
static int      g_vb_active  = 0;
static uint32_t g_vb_t0_ms   = 0;
static int      g_vb_pct     = 0;

static void vb_append_str(char *dst, int cap, const char *src)
{
    int i = 0;
    while (dst[i] && i < cap - 1) i++;
    int j = 0;
    while (src[j] && i < cap - 1) dst[i++] = src[j++];
    dst[i] = 0;
}

static void vb_append_u32(char *dst, int cap, uint32_t v)
{
    char tmp[12];
    int n = 0;
    if (v == 0) { tmp[n++] = '0'; }
    else { while (v && n < 11) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; } }
    char rev[12];
    for (int i = 0; i < n; i++) rev[i] = tmp[n - 1 - i];
    rev[n] = 0;
    vb_append_str(dst, cap, rev);
}

static void vb_fmt_ts(char *out, uint32_t ms)
{
    uint32_t s  = (ms / 1000u) % 100u;
    uint32_t cs = (ms % 1000u) / 10u; /* hundredths */
    out[0] = '[';
    out[1] = (char)('0' + (s / 10u));
    out[2] = (char)('0' + (s % 10u));
    out[3] = '.';
    out[4] = (char)('0' + (cs / 10u));
    out[5] = (char)('0' + (cs % 10u));
    out[6] = ']';
    out[7] = ' ';
    out[8] = 0;
}

static uint16_t vb_level_col(int level)
{
    switch (level) {
    case VBOOT_OK:   return rgb565(92, 240, 128);  /* Darwin terminal green */
    case VBOOT_WARN: return rgb565(252, 200, 68);  /* Warm amber */
    case VBOOT_ERR:  return rgb565(250, 76, 76);   /* Alert red */
    default:         return rgb565(196, 212, 232); /* Crisp silver-cyan */
    }
}

static void vboot_redraw(void)
{
    gfx_fill_rect(0, 0, LCD_W, LCD_H, 0x0000);

    /* Crisp Darwin-style kernel header */
    gfx_draw_text(&font_ui_sm_bold, 6, 4, "Dark Classic OS v5 (S5L8730)", rgb565(245, 248, 255), 255);
    gfx_draw_text(&font_micro, 6, 19, "ARM1176JZ-S 275MHz • 64MB • -v", rgb565(96, 194, 255), 255);
    gfx_fill_rect(0, 31, LCD_W, 1, rgb565(42, 50, 66));

    /* Terminal log stream */
    for (int i = 0; i < g_vb_count; i++) {
        int y = VB_TOP_Y + i * VB_LINE_H;
        char ts[10];
        vb_fmt_ts(ts, g_vb_lines[i].ms);
        gfx_draw_text(&font_micro, 4, y, ts, rgb565(102, 114, 132), 255);
        gfx_draw_text_clipped(&font_micro, 44, y, LCD_W - 48, g_vb_lines[i].text, g_vb_lines[i].col, 255);
    }

    /* Footer progress bar + hold-Select hint */
    gfx_fill_rect(0, LCD_H - 28, LCD_W, 1, rgb565(34, 40, 52));
    gfx_fill_rect(6, LCD_H - 22, LCD_W - 12, 6, rgb565(22, 26, 36));
    int pw = ((LCD_W - 12) * g_vb_pct) / 100;
    if (pw > LCD_W - 12) pw = LCD_W - 12;
    if (pw > 0)
        gfx_fill_rect(6, LCD_H - 22, pw, 6, rgb565(74, 224, 118));
    gfx_draw_text_centered(&font_micro, LCD_W / 2, LCD_H - 13,
                           "Select basili tut: logu duraklat", rgb565(126, 138, 158), 235);

    hal_lcd_present();
}

void vboot_begin(int enabled)
{
    g_vb_active = enabled ? 1 : 0;
    g_vb_count  = 0;
    g_vb_pct    = 5;
    g_vb_t0_ms  = hal_msec();

    if (g_vb_active) {
        vboot_redraw();
    } else {
        /* Clean 2009 Glossy Black Apple Glass Orb splash */
        gfx_fill_rect(0, 0, LCD_W, LCD_H, 0x0000);
        gfx_classic_tile(LCD_W / 2, LCD_H / 2, 8, 0);
        hal_lcd_present();
    }
}

int vboot_is_active(void) { return g_vb_active; }

void vboot_set_progress(int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    g_vb_pct = pct;
}

void vboot_log(int level, const char *subsys, const char *msg)
{
    if (!g_vb_active) return;

    if (g_vb_count >= VB_MAX_LINES) {
        memmove(&g_vb_lines[0], &g_vb_lines[1], (size_t)(VB_MAX_LINES - 1) * sizeof(VbLine));
        g_vb_count = VB_MAX_LINES - 1;
    }

    VbLine *ln = &g_vb_lines[g_vb_count++];
    ln->text[0] = 0;
    if (subsys && subsys[0]) {
        vb_append_str(ln->text, VB_LINE_LEN, subsys);
        vb_append_str(ln->text, VB_LINE_LEN, ": ");
    }
    if (msg) vb_append_str(ln->text, VB_LINE_LEN, msg);
    ln->col = vb_level_col(level);
    ln->ms  = hal_msec() - g_vb_t0_ms;

    vboot_redraw();
}

void vboot_log_u32(int level, const char *subsys, const char *prefix, uint32_t val, const char *suffix)
{
    if (!g_vb_active) return;
    char buf[48];
    buf[0] = 0;
    if (prefix) vb_append_str(buf, sizeof(buf), prefix);
    vb_append_u32(buf, sizeof(buf), val);
    if (suffix) vb_append_str(buf, sizeof(buf), suffix);
    vboot_log(level, subsys, buf);
}

void vboot_finish(uint32_t hold_ms)
{
    if (!g_vb_active) return;
    g_vb_pct = 100;
    vboot_redraw();

    uint32_t start = hal_msec();
    InputState in;
    while ((hal_msec() - start) < hold_ms) {
        hal_wheel_poll(&in);
        if (in.held & BTN_SELECT) {
            /* Freeze console while user holds Select to read boot diagnostics! */
            while (in.held & BTN_SELECT) {
                hal_udelay(25000);
                hal_wheel_poll(&in);
            }
            break;
        }
        hal_udelay(20000);
    }
    g_vb_active = 0;
}

#ifdef HOST_SIM
void vboot_render_sim_demo(void)
{
    g_vb_active = 1;
    g_vb_count = 0;
    g_vb_pct = 100;
    static const struct { uint32_t ms; int lv; const char *s; const char *m; } DEMO[] = {
        {   4, VBOOT_OK,   "mmu",   "L1 WB 0x08000000..0x0BFFFFFF" },
        {   9, VBOOT_OK,   "vic",   "IRQ0/1 masked, WDT disabled" },
        {  16, VBOOT_OK,   "i2c",   "bus0 0x3C60 + bus1 0x3C90 OK" },
        {  24, VBOOT_OK,   "pmu",   "D1759 4080mV (86%) USB=0" },
        {  31, VBOOT_OK,   "wheel", "ClickWheel IRQ23 touch+btn OK" },
        {  39, VBOOT_OK,   "lcd",   "PL080 DMAC0 ch1 (3.8ms/fr)" },
        {  48, VBOOT_OK,   "accel", "LIS331DLM @ 0x12 WHO=0x12" },
        {  65, VBOOT_OK,   "pwr",   "Timer5 IRQ7 WFI=OK (12ms)" },
        {  72, VBOOT_INFO, "nand",  "mounting S5L8730 FTL + FAT32" },
        { 390, VBOOT_OK,   "nand",  "FAT32 R/W mounted + flush OK" },
        { 408, VBOOT_OK,   "cfg",   "/.rockbox/dark_classic.cfg v2" },
        { 420, VBOOT_OK,   "dvfs",  "Dengeli: 275/137/68MHz + WFI" },
        { 442, VBOOT_OK,   "audio", "CS42L58 + LM48557 B1 HP:0" },
        { 510, VBOOT_INFO, "music", "6 tracks, 6 artists, 1 wp" },
        { 545, VBOOT_INFO, "games", "4 iPod + 2 .ipg + 2 GBA + 2 GB" },
        { 560, VBOOT_INFO, "ai",    "SmolLM2-135M arena 59.75MB" },
        { 585, VBOOT_OK,   "boot",  "starting Dark Classic OS v5..." },
    };
    int n = (int)(sizeof(DEMO) / sizeof(DEMO[0]));
    for (int i = 0; i < n && i < VB_MAX_LINES; i++) {
        VbLine *ln = &g_vb_lines[g_vb_count++];
        ln->text[0] = 0;
        vb_append_str(ln->text, VB_LINE_LEN, DEMO[i].s);
        vb_append_str(ln->text, VB_LINE_LEN, ": ");
        vb_append_str(ln->text, VB_LINE_LEN, DEMO[i].m);
        ln->col = vb_level_col(DEMO[i].lv);
        ln->ms  = DEMO[i].ms;
    }
    vboot_redraw();
    g_vb_active = 0;
}
#endif
