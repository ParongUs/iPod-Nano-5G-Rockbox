#include "gfx.h"
#include "ui_app.h"
#include <string.h>

static ClassicTheme g_theme;
static const FontDef *g_ui_font = &font_ui_md_bold;

void gfx_set_ui_font(int size_idx, int bold)
{
    if (size_idx == 0)
        g_ui_font = bold ? &font_ui_sm_bold : &font_ui_sm_reg;
    else if (size_idx == 2)
        g_ui_font = bold ? &font_ui_lg_bold : &font_ui_lg_reg;
    else
        g_ui_font = bold ? &font_ui_md_bold : &font_ui_md_reg;
}

const FontDef *gfx_ui_font(void) { return g_ui_font; }

static inline int isqrt32(uint32_t v)
{
    uint32_t r = 0, bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit != 0) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return (int)r;
}

void gfx_set_classic_theme(int mode, int hi_idx)
{
    switch (mode % THEME_MODE_COUNT) {
    case THEME_OLED_BLACK:
        g_theme.bg        = rgb565(0, 0, 0);
        g_theme.split_top = rgb565(18, 20, 28);
        g_theme.split_bot = rgb565(0, 0, 0);
        g_theme.split_div = rgb565(34, 38, 48);
        g_theme.bar_top   = rgb565(36, 40, 50);
        g_theme.bar_mid   = rgb565(18, 21, 28);
        g_theme.bar_bot   = rgb565(8, 10, 14);
        g_theme.bar_line  = rgb565(48, 54, 66);
        g_theme.bar_text  = rgb565(246, 248, 252);
        g_theme.text      = rgb565(244, 246, 252);
        g_theme.text_dim  = rgb565(146, 154, 172);
        g_theme.row_line  = rgb565(20, 24, 30);
        g_theme.is_light  = 0;
        break;
    case THEME_LIGHT_ORIG:
        /* 1-to-1 Factory 2009 White Apple iPod Nano 5G */
        g_theme.bg        = rgb565(255, 255, 255);
        g_theme.split_top = rgb565(168, 182, 200);
        g_theme.split_bot = rgb565(58, 68, 84);
        g_theme.split_div = rgb565(168, 174, 184);
        g_theme.bar_top   = rgb565(246, 248, 252);
        g_theme.bar_mid   = rgb565(214, 220, 228);
        g_theme.bar_bot   = rgb565(188, 194, 204);
        g_theme.bar_line  = rgb565(138, 144, 154);
        g_theme.bar_text  = rgb565(14, 16, 20);
        g_theme.text      = rgb565(10, 12, 16);
        g_theme.text_dim  = rgb565(98, 106, 120);
        g_theme.row_line  = rgb565(234, 237, 242);
        g_theme.is_light  = 1;
        break;
    case THEME_MIDNIGHT_NAVY:
        /* Deep Midnight Sapphire Blue */
        g_theme.bg        = rgb565(8, 17, 34);
        g_theme.split_top = rgb565(20, 44, 82);
        g_theme.split_bot = rgb565(5, 11, 24);
        g_theme.split_div = rgb565(34, 62, 104);
        g_theme.bar_top   = rgb565(36, 66, 112);
        g_theme.bar_mid   = rgb565(18, 38, 72);
        g_theme.bar_bot   = rgb565(10, 22, 46);
        g_theme.bar_line  = rgb565(52, 86, 138);
        g_theme.bar_text  = rgb565(236, 246, 255);
        g_theme.text      = rgb565(230, 242, 255);
        g_theme.text_dim  = rgb565(136, 168, 208);
        g_theme.row_line  = rgb565(18, 34, 62);
        g_theme.is_light  = 0;
        break;
    case THEME_EMERALD_PRO:
        /* Dark Studio Forest Emerald */
        g_theme.bg        = rgb565(7, 22, 18);
        g_theme.split_top = rgb565(18, 56, 46);
        g_theme.split_bot = rgb565(4, 14, 11);
        g_theme.split_div = rgb565(30, 74, 62);
        g_theme.bar_top   = rgb565(32, 78, 66);
        g_theme.bar_mid   = rgb565(16, 46, 38);
        g_theme.bar_bot   = rgb565(8, 28, 23);
        g_theme.bar_line  = rgb565(48, 102, 88);
        g_theme.bar_text  = rgb565(234, 252, 246);
        g_theme.text      = rgb565(228, 250, 242);
        g_theme.text_dim  = rgb565(126, 180, 164);
        g_theme.row_line  = rgb565(16, 42, 35);
        g_theme.is_light  = 0;
        break;
    case THEME_CRIMSON_DARK:
        /* Anodized (PRODUCT)RED Dark Burgundy */
        g_theme.bg        = rgb565(24, 8, 12);
        g_theme.split_top = rgb565(68, 18, 28);
        g_theme.split_bot = rgb565(14, 4, 7);
        g_theme.split_div = rgb565(92, 30, 42);
        g_theme.bar_top   = rgb565(98, 28, 42);
        g_theme.bar_mid   = rgb565(58, 14, 24);
        g_theme.bar_bot   = rgb565(34, 8, 14);
        g_theme.bar_line  = rgb565(128, 44, 60);
        g_theme.bar_text  = rgb565(255, 240, 244);
        g_theme.text      = rgb565(252, 236, 240);
        g_theme.text_dim  = rgb565(204, 140, 154);
        g_theme.row_line  = rgb565(46, 16, 22);
        g_theme.is_light  = 0;
        break;
    case THEME_RETRO_AMBER:
        /* Vintage Hi-Fi / Warm Amber Phosphor Studio */
        g_theme.bg        = rgb565(20, 14, 6);
        g_theme.split_top = rgb565(58, 40, 14);
        g_theme.split_bot = rgb565(12, 8, 3);
        g_theme.split_div = rgb565(84, 58, 22);
        g_theme.bar_top   = rgb565(82, 56, 20);
        g_theme.bar_mid   = rgb565(48, 32, 10);
        g_theme.bar_bot   = rgb565(28, 18, 5);
        g_theme.bar_line  = rgb565(112, 78, 30);
        g_theme.bar_text  = rgb565(255, 214, 120);
        g_theme.text      = rgb565(255, 206, 106);
        g_theme.text_dim  = rgb565(188, 142, 68);
        g_theme.row_line  = rgb565(42, 28, 10);
        g_theme.is_light  = 0;
        break;
    case THEME_CYBER_VIOLET:
        /* Midnight Ultraviolet / Amethyst */
        g_theme.bg        = rgb565(17, 10, 30);
        g_theme.split_top = rgb565(48, 26, 84);
        g_theme.split_bot = rgb565(10, 6, 18);
        g_theme.split_div = rgb565(70, 42, 114);
        g_theme.bar_top   = rgb565(72, 42, 118);
        g_theme.bar_mid   = rgb565(40, 22, 70);
        g_theme.bar_bot   = rgb565(22, 12, 40);
        g_theme.bar_line  = rgb565(98, 62, 152);
        g_theme.bar_text  = rgb565(246, 238, 255);
        g_theme.text      = rgb565(242, 232, 255);
        g_theme.text_dim  = rgb565(174, 148, 212);
        g_theme.row_line  = rgb565(34, 20, 58);
        g_theme.is_light  = 0;
        break;
    case THEME_WARM_PAPER:
        /* Soft Vintage Champagne / Cream Light Theme */
        g_theme.bg        = rgb565(247, 241, 229);
        g_theme.split_top = rgb565(202, 188, 166);
        g_theme.split_bot = rgb565(96, 84, 68);
        g_theme.split_div = rgb565(192, 178, 158);
        g_theme.bar_top   = rgb565(244, 236, 220);
        g_theme.bar_mid   = rgb565(220, 208, 188);
        g_theme.bar_bot   = rgb565(198, 184, 162);
        g_theme.bar_line  = rgb565(156, 142, 122);
        g_theme.bar_text  = rgb565(38, 30, 22);
        g_theme.text      = rgb565(34, 26, 18);
        g_theme.text_dim  = rgb565(118, 102, 84);
        g_theme.row_line  = rgb565(226, 218, 202);
        g_theme.is_light  = 1;
        break;
    default: /* THEME_DARK_SLATE — Default 2009 Apple Classic Dark Titanium! */
        g_theme.bg        = rgb565(14, 16, 22);
        g_theme.split_top = rgb565(34, 40, 54);
        g_theme.split_bot = rgb565(8, 10, 15);
        g_theme.split_div = rgb565(46, 54, 68);
        g_theme.bar_top   = rgb565(56, 62, 76);
        g_theme.bar_mid   = rgb565(30, 34, 44);
        g_theme.bar_bot   = rgb565(18, 21, 28);
        g_theme.bar_line  = rgb565(68, 76, 92);
        g_theme.bar_text  = rgb565(245, 247, 252);
        g_theme.text      = rgb565(240, 244, 250);
        g_theme.text_dim  = rgb565(150, 160, 178);
        g_theme.row_line  = rgb565(26, 30, 40);
        g_theme.is_light  = 0;
        break;
    }

    /* Authentic 2009 Apple Glossy Aqua / Metallic Selection Bar */
    switch (hi_idx % HI_COUNT) {
    case HI_GRAPHITE:
        g_theme.hi_top  = rgb565(98, 108, 126);
        g_theme.hi_mid  = rgb565(62, 70, 84);
        g_theme.hi_bot  = rgb565(40, 46, 58);
        g_theme.hi_edge = rgb565(138, 150, 172);
        g_theme.accent  = rgb565(146, 162, 190);
        break;
    case HI_CRIMSON:
        g_theme.hi_top  = rgb565(242, 70, 98);
        g_theme.hi_mid  = rgb565(198, 28, 58);
        g_theme.hi_bot  = rgb565(142, 14, 38);
        g_theme.hi_edge = rgb565(255, 128, 148);
        g_theme.accent  = rgb565(246, 74, 102);
        break;
    case HI_EMERALD:
        g_theme.hi_top  = rgb565(46, 208, 168);
        g_theme.hi_mid  = rgb565(22, 154, 122);
        g_theme.hi_bot  = rgb565(12, 106, 84);
        g_theme.hi_edge = rgb565(114, 236, 206);
        g_theme.accent  = rgb565(48, 212, 172);
        break;
    case HI_AMBER:
        g_theme.hi_top  = rgb565(250, 168, 46);
        g_theme.hi_mid  = rgb565(216, 120, 14);
        g_theme.hi_bot  = rgb565(166, 82, 6);
        g_theme.hi_edge = rgb565(255, 206, 112);
        g_theme.accent  = rgb565(250, 172, 50);
        break;
    case HI_VIOLET:
        g_theme.hi_top  = rgb565(168, 96, 255);
        g_theme.hi_mid  = rgb565(118, 48, 216);
        g_theme.hi_bot  = rgb565(80, 26, 162);
        g_theme.hi_edge = rgb565(208, 156, 255);
        g_theme.accent  = rgb565(174, 106, 255);
        break;
    case HI_ROSE_GOLD:
        g_theme.hi_top  = rgb565(232, 146, 154);
        g_theme.hi_mid  = rgb565(184, 96, 106);
        g_theme.hi_bot  = rgb565(136, 62, 72);
        g_theme.hi_edge = rgb565(250, 188, 194);
        g_theme.accent  = rgb565(234, 148, 158);
        break;
    default: /* HI_APPLE_BLUE — Exact 2009 iPod Nano 5G Aqua Gloss Blue */
        g_theme.hi_top  = rgb565(78, 184, 255);
        g_theme.hi_mid  = rgb565(26, 128, 236);
        g_theme.hi_bot  = rgb565(10, 82, 194);
        g_theme.hi_edge = rgb565(140, 214, 255);
        g_theme.accent  = rgb565(64, 166, 255);
        break;
    }
}

const ClassicTheme *gfx_get_theme(void) { return &g_theme; }

static inline void put_px_a(int x, int y, uint16_t c, int a)
{
    if ((unsigned)x < LCD_W && (unsigned)y < LCD_H)
        g_fb[y][x] = blend565(g_fb[y][x], c, a);
}

void gfx_fill_rect(int x, int y, int w, int h, uint16_t c)
{
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > LCD_W ? LCD_W : x + w;
    int y1 = y + h > LCD_H ? LCD_H : y + h;
    for (int yy = y0; yy < y1; yy++)
        for (int xx = x0; xx < x1; xx++)
            g_fb[yy][xx] = c;
}

void gfx_fill_rect_alpha(int x, int y, int w, int h, uint16_t c, int alpha)
{
    if (alpha >= 255) { gfx_fill_rect(x, y, w, h, c); return; }
    if (alpha <= 0) return;
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > LCD_W ? LCD_W : x + w;
    int y1 = y + h > LCD_H ? LCD_H : y + h;
    for (int yy = y0; yy < y1; yy++)
        for (int xx = x0; xx < x1; xx++)
            g_fb[yy][xx] = blend565(g_fb[yy][xx], c, alpha);
}

void gfx_fill_vgrad(int x, int y, int w, int h, uint16_t top, uint16_t bot)
{
    if (w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > LCD_W ? LCD_W : x + w;
    int y1 = y + h > LCD_H ? LCD_H : y + h;
    int tr = ((top >> 11) & 0x1F) * 8, tg = ((top >> 5) & 0x3F) * 4, tb = (top & 0x1F) * 8;
    int br = ((bot >> 11) & 0x1F) * 8, bg = ((bot >> 5) & 0x3F) * 4, bb = (bot & 0x1F) * 8;
    static const int8_t BAYER2[2][2] = { { 0, 4 }, { 6, 2 } };
    for (int yy = y0; yy < y1; yy++) {
        int t = (h > 1) ? ((yy - y) * 256) / (h - 1) : 0;
        int cr = tr + (((br - tr) * t) >> 8);
        int cg = tg + (((bg - tg) * t) >> 8);
        int cb = tb + (((bb - tb) * t) >> 8);
        const int8_t *brow = BAYER2[yy & 1];
        for (int xx = x0; xx < x1; xx++) {
            int d = brow[xx & 1];
            g_fb[yy][xx] = rgb565(cr + d, cg + (d >> 1), cb + d);
        }
    }
}

void gfx_blit_wallpaper(void)
{
    gfx_fill_vgrad(0, 0, LCD_W, LCD_H, g_theme.split_top, g_theme.bg);
}

void gfx_hairline(int x, int y, int w)
{
    gfx_fill_rect(x, y, w, 1, g_theme.row_line);
}

static inline int rrect_sdf4(int px, int py, int x, int y, int w, int h, int r)
{
    int hx = w * 2, hy = h * 2;
    int cx = x * 4 + hx - 2;
    int cy = y * 4 + hy - 2;
    int qx = px * 4 - cx; if (qx < 0) qx = -qx;
    int qy = py * 4 - cy; if (qy < 0) qy = -qy;
    int r4 = r * 4;
    int dx = qx - (hx - r4);
    int dy = qy - (hy - r4);
    if (dx > 0 && dy > 0)
        return isqrt32((uint32_t)(dx * dx + dy * dy)) - r4;
    return (dx > dy ? dx : dy) - r4;
}

void gfx_fill_round_rect(int x, int y, int w, int h, int r, uint16_t c, int alpha)
{
    if (w <= 0 || h <= 0 || alpha <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    int x0 = x - 1 < 0 ? 0 : x - 1, y0 = y - 1 < 0 ? 0 : y - 1;
    int x1 = x + w + 1 > LCD_W ? LCD_W : x + w + 1;
    int y1 = y + h + 1 > LCD_H ? LCD_H : y + h + 1;
    for (int yy = y0; yy < y1; yy++) {
        int mid = (yy >= y + r && yy < y + h - r);
        for (int xx = x0; xx < x1; xx++) {
            if (mid && xx >= x && xx < x + w) {
                g_fb[yy][xx] = blend565(g_fb[yy][xx], c, alpha);
                continue;
            }
            int d4 = rrect_sdf4(xx, yy, x, y, w, h, r);
            if (d4 <= -2) g_fb[yy][xx] = blend565(g_fb[yy][xx], c, alpha);
            else if (d4 < 4) {
                int a = (alpha * ((4 - d4) * 255 / 6)) >> 8;
                if (a > 0) g_fb[yy][xx] = blend565(g_fb[yy][xx], c, a);
            }
        }
    }
}

void gfx_fill_circle_aa(int cx, int cy, int r, uint16_t c, int alpha)
{
    int r4 = r * 4;
    for (int dy = -r - 1; dy <= r + 1; dy++) {
        int yy = cy + dy; if ((unsigned)yy >= LCD_H) continue;
        for (int dx = -r - 1; dx <= r + 1; dx++) {
            int xx = cx + dx; if ((unsigned)xx >= LCD_W) continue;
            int d4 = isqrt32((uint32_t)((dx * 4) * (dx * 4) + (dy * 4) * (dy * 4))) - r4;
            if (d4 <= -2) g_fb[yy][xx] = blend565(g_fb[yy][xx], c, alpha);
            else if (d4 < 4) {
                int a = (alpha * ((4 - d4) * 255 / 6)) >> 8;
                if (a > 0) g_fb[yy][xx] = blend565(g_fb[yy][xx], c, a);
            }
        }
    }
}

void gfx_stroke_circle_aa(int cx, int cy, int r, int thick, uint16_t c, int alpha)
{
    int ro = r + thick, r4 = r * 4, t4 = thick * 2;
    for (int dy = -ro - 1; dy <= ro + 1; dy++) {
        int yy = cy + dy; if ((unsigned)yy >= LCD_H) continue;
        for (int dx = -ro - 1; dx <= ro + 1; dx++) {
            int xx = cx + dx; if ((unsigned)xx >= LCD_W) continue;
            int d = isqrt32((uint32_t)((dx * 4) * (dx * 4) + (dy * 4) * (dy * 4))) - r4;
            if (d < 0) d = -d;
            if (d <= t4) g_fb[yy][xx] = blend565(g_fb[yy][xx], c, alpha);
            else if (d < t4 + 4) {
                int a = (alpha * (t4 + 4 - d)) >> 2;
                if (a > 0) g_fb[yy][xx] = blend565(g_fb[yy][xx], c, a);
            }
        }
    }
}

void gfx_draw_line_aa(int x0, int y0, int x1, int y1, uint16_t c, int alpha)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = -(y1 > y0 ? y1 - y0 : y0 - y1), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        put_px_a(x0, y0, c, alpha);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void gfx_draw_thick_line(int x0, int y0, int x1, int y1, int thick, uint16_t c, int alpha)
{
    int dx = x1 - x0, dy = y1 - y0;
    int steps = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    if (ady > steps) steps = ady;
    if (steps == 0) { gfx_fill_circle_aa(x0, y0, thick, c, alpha); return; }
    for (int i = 0; i <= steps; i++) {
        int px = x0 + (dx * i) / steps, py = y0 + (dy * i) / steps;
        if (thick <= 1) put_px_a(px, py, c, alpha);
        else gfx_fill_circle_aa(px, py, thick, c, alpha);
    }
}

/* Clean dark panel wrapper used by games.c */
void gfx_glass_panel(int x, int y, int w, int h, int r, uint16_t tint, int dark_alpha, int selected, uint16_t accent)
{
    uint16_t bg = selected ? blend565(rgb565(26, 34, 48), accent, 48) : rgb565(18, 22, 30);
    if (tint != 0) bg = blend565(bg, tint, 32);
    gfx_fill_round_rect(x, y, w, h, r, bg, dark_alpha > 220 ? 240 : 220);
    uint16_t bd = selected ? accent : rgb565(58, 66, 82);
    gfx_fill_rect_alpha(x + r, y, w - 2 * r, 1, bd, 195);
    gfx_fill_rect_alpha(x + r, y + h - 1, w - 2 * r, 1, rgb565(30, 36, 48), 170);
}

void gfx_glass_progress(int x, int y, int w, int h, int permille, uint16_t accent)
{
    if (permille < 0) permille = 0;
    if (permille > 1000) permille = 1000;
    gfx_fill_round_rect(x, y, w, h, h / 2, rgb565(42, 48, 60), 210);
    int fw = (w * permille) / 1000;
    if (fw > 0) gfx_fill_round_rect(x, y, fw, h, h / 2, accent, 245);
}

/* ============================================================================
 *  2009 APPLE iPOD NANO 5G CLASSIC SKEUOMORPHIC WIDGETS
 * ============================================================================ */
void gfx_classic_topbar(const char *title, int bat_pct, int charging, int hold_locked, int play_state)
{
    /* Iconic 24px 2009 brushed metallic titanium header with glossy upper half */
    gfx_fill_rect(0, 0, LCD_W, 1, blend565(g_theme.bar_top, 0xFFFF, g_theme.is_light ? 60 : 42));
    gfx_fill_vgrad(0, 1, LCD_W, 11, g_theme.bar_top, g_theme.bar_mid);
    gfx_fill_vgrad(0, 12, LCD_W, 11, g_theme.bar_mid, g_theme.bar_bot);
    gfx_fill_rect(0, 23, LCD_W, 1, g_theme.bar_line);

    /* Format crisp battery percentage ("86%") right next to the 2009 battery glyph! */
    if (bat_pct < 0) bat_pct = 0;
    if (bat_pct > 100) bat_pct = 100;
    char pbuf[8];
    int pi = 0;
    if (bat_pct >= 100) { pbuf[pi++] = '1'; pbuf[pi++] = '0'; pbuf[pi++] = '0'; }
    else {
        if (bat_pct >= 10) pbuf[pi++] = (char)('0' + (bat_pct / 10));
        pbuf[pi++] = (char)('0' + (bat_pct % 10));
    }
    pbuf[pi++] = '%';
    pbuf[pi] = 0;

    int bat_x = LCD_W - 30;
    int pct_w = gfx_measure_text(&font_micro, pbuf);
    int pct_x = bat_x - 3 - pct_w;
    int pct_y = (23 - font_micro.line_h) / 2;
    uint16_t pct_col = charging ? rgb565(106, 238, 128)
                                : ((bat_pct <= 15) ? rgb565(250, 88, 78) : g_theme.bar_text);
    if (!g_theme.is_light)
        gfx_draw_text(&font_micro, pct_x, pct_y + 1, pbuf, 0x0000, 150);
    gfx_draw_text(&font_micro, pct_x, pct_y, pbuf, pct_col, 245);

    int glyph_x = pct_x - 10;
    if (hold_locked)
        gfx_draw_lock_glyph(glyph_x, 12, rgb565(250, 180, 46));
    else if (play_state == 1)
        gfx_draw_play_glyph(glyph_x, 12, 4, g_theme.accent);
    else if (play_state == 2)
        gfx_draw_pause_glyph(glyph_x, 12, 4, g_theme.text_dim);

    gfx_draw_battery(bat_x, 6, bat_pct, charging, g_theme.is_light);

    int max_title_w = glyph_x - 16;
    if (max_title_w < 80) max_title_w = 80;
    int ty = (23 - font_topbar.line_h) / 2;
    /* Crisp subtle 2009 engraved drop shadow on header title */
    if (!g_theme.is_light)
        gfx_draw_text_clipped(&font_topbar, 8, ty + 1, max_title_w, title, 0x0000, 180);
    gfx_draw_text_clipped(&font_topbar, 8, ty, max_title_w, title, g_theme.bar_text, 255);
}

void gfx_classic_selbar(int x, int y, int w, int h)
{
    /* Iconic 2009 Apple 2-stage aqua/glass glossy selection highlight bar */
    int mid = h / 2;
    gfx_fill_rect(x, y, w, 1, g_theme.hi_edge);
    gfx_fill_vgrad(x, y + 1, w, mid - 1, g_theme.hi_top, blend565(g_theme.hi_top, g_theme.hi_mid, 140));
    gfx_fill_vgrad(x, y + mid, w, h - mid - 1, g_theme.hi_mid, g_theme.hi_bot);
    gfx_fill_rect(x, y + h - 1, w, 1, blend565(g_theme.hi_bot, 0x0000, 110));
}

void gfx_classic_scrollbar(int y_top, int height, int scroll, int vis, int total)
{
    if (total <= vis || height <= 16) return;
    int sx = LCD_W - 7;
    uint16_t track = g_theme.is_light ? rgb565(228, 232, 238) : rgb565(22, 26, 36);
    uint16_t thumb = g_theme.is_light ? rgb565(132, 142, 158) : rgb565(92, 104, 126);
    gfx_fill_round_rect(sx, y_top + 2, 5, height - 4, 2, track, 255);
    int th = ((height - 8) * vis) / total;
    if (th < 18) th = 18;
    int ty = y_top + 4 + (((height - 8 - th) * scroll) / (total - vis));
    gfx_fill_round_rect(sx + 1, ty, 3, th, 1, thumb, 255);
}

void gfx_classic_scrubber(int x, int y, int w, int h, int permille)
{
    if (permille < 0) permille = 0;
    if (permille > 1000) permille = 1000;
    uint16_t trk_top = g_theme.is_light ? rgb565(198, 204, 214) : rgb565(20, 24, 32);
    uint16_t trk_bot = g_theme.is_light ? rgb565(234, 238, 244) : rgb565(46, 52, 66);
    uint16_t border  = g_theme.is_light ? rgb565(146, 154, 168) : rgb565(72, 82, 100);
    gfx_fill_rect(x, y, w, h, border);
    gfx_fill_vgrad(x + 1, y + 1, w - 2, h - 2, trk_top, trk_bot);
    int fw = ((w - 2) * permille) / 1000;
    if (fw > 0) {
        int mid = (h - 2) / 2;
        gfx_fill_vgrad(x + 1, y + 1, fw, mid, g_theme.hi_edge, g_theme.hi_top);
        gfx_fill_vgrad(x + 1, y + 1 + mid, fw, (h - 2) - mid, g_theme.hi_mid, g_theme.hi_bot);
    }
}

/* 2009 Apple Leopard/Nano stage spotlight + glossy reflective glass horizon */
void gfx_classic_spotlight(int x0, int y0, int w, int h, int cx, int cy)
{
    int x1 = x0 + w > LCD_W ? LCD_W : x0 + w;
    int y1 = y0 + h > LCD_H ? LCD_H : y0 + h;
    uint16_t glow = g_theme.is_light ? 0xFFFF : blend565(rgb565(78, 92, 118), g_theme.accent, 36);
    for (int yy = y0; yy < y1; yy++) {
        int dy = yy - cy;
        int dy2 = dy * dy;
        for (int xx = x0; xx < x1; xx++) {
            int dx = xx - cx;
            int d2 = dx * dx + dy2;
            if (d2 < 6400) { /* radius 80px soft spotlight */
                int a = ((6400 - d2) * (g_theme.is_light ? 65 : 52)) / 6400;
                g_fb[yy][xx] = blend565(g_fb[yy][xx], glow, a);
            }
        }
    }
    /* Glossy stage horizon line right under the artwork */
    int hy = cy + APPLE_TILE_SZ / 2 + 2;
    if (hy > y0 && hy < y1 - 2) {
        gfx_fill_rect_alpha(x0 + 4, hy, w - 8, 1, 0xFFFF, g_theme.is_light ? 75 : 32);
        gfx_fill_vgrad(x0, hy + 1, w, y1 - hy - 1,
                       g_theme.is_light ? rgb565(46, 54, 68) : rgb565(18, 22, 30),
                       g_theme.is_light ? rgb565(22, 26, 34) : rgb565(4, 5, 8));
    }
}

void gfx_classic_tile(int cx, int cy, int tile_idx, int with_reflection)
{
    if (tile_idx < 0 || tile_idx >= APPLE_TILE_COUNT) return;
    const AppleTileRGBA *t = &APPLE_TILES[tile_idx];
    int sz = APPLE_TILE_SZ;
    int x0 = cx - sz / 2, y0 = cy - sz / 2;
    for (int py = 0; py < sz; py++) {
        int dy = y0 + py; if ((unsigned)dy >= LCD_H) continue;
        const uint16_t *rr = &t->rgb565[py * sz];
        const uint8_t  *aa = &t->alpha[py * sz];
        for (int px = 0; px < sz; px++) {
            uint8_t a = aa[px]; if (!a) continue;
            int dx = x0 + px; if ((unsigned)dx >= LCD_W) continue;
            g_fb[dy][dx] = blend565(g_fb[dy][dx], rr[px], a);
        }
    }
    if (with_reflection) {
        int ref_h = 28;
        for (int ry = 0; ry < ref_h; ry++) {
            int dy = y0 + sz + 2 + ry; if ((unsigned)dy >= LCD_H) continue;
            int sy = sz - 1 - ry;
            int fade = ((ref_h - ry) * 92) / ref_h;
            const uint16_t *rr = &t->rgb565[sy * sz];
            const uint8_t  *aa = &t->alpha[sy * sz];
            for (int px = 0; px < sz; px++) {
                int a = (aa[px] * fade) >> 8;
                if (!a) continue;
                int dx = x0 + px; if ((unsigned)dx >= LCD_W) continue;
                g_fb[dy][dx] = blend565(g_fb[dy][dx], rr[px], a);
            }
        }
    }
}

void gfx_classic_album_art(int x, int y, int sz, uint32_t seed, int with_reflection)
{
    static const uint8_t PAL[][6] = {
        { 58, 76, 114,  14, 18, 28 },
        { 98, 42, 62,   20, 10, 16 },
        { 36, 92, 96,   10, 22, 28 },
        { 96, 68, 38,   22, 14, 10 },
        { 72, 52, 108,  16, 12, 26 },
        { 46, 84, 58,   12, 20, 14 },
    };
    const uint8_t *p = PAL[seed % 6];

    for (int yy = 0; yy < sz; yy++) {
        int dy = y + yy; if ((unsigned)dy >= LCD_H) continue;
        int ny = (yy * 255) / (sz ? sz : 1);
        for (int xx = 0; xx < sz; xx++) {
            int dx = x + xx; if ((unsigned)dx >= LCD_W) continue;
            int nx = (xx * 255) / (sz ? sz : 1);
            int d = (nx + ny) >> 1;
            int cr = (p[0] * (255 - d) + p[3] * d) >> 8;
            int cg = (p[1] * (255 - d) + p[4] * d) >> 8;
            int cb = (p[2] * (255 - d) + p[5] * d) >> 8;
            /* Iconic 2009 diagonal glass album jewel-case gloss! */
            if (yy * 2 + xx < sz) {
                int sh = ((sz - (yy * 2 + xx)) * 46) / sz;
                cr += sh; cg += sh; cb += sh;
            }
            g_fb[dy][dx] = rgb565(cr, cg, cb);
        }
    }
    uint16_t bd = g_theme.is_light ? rgb565(152, 160, 174) : rgb565(76, 86, 104);
    gfx_fill_rect(x, y, sz, 1, blend565(bd, 0xFFFF, 60));
    gfx_fill_rect(x, y + sz - 1, sz, 1, bd);
    gfx_fill_rect(x, y, 1, sz, bd);
    gfx_fill_rect(x + sz - 1, y, 1, sz, bd);

    /* Composite Apple's authentic silver beamed note (TILE_NOTE = 9) */
    gfx_classic_tile(x + sz / 2, y + sz / 2, 9, 0);

    if (with_reflection) {
        int ref_h = 26;
        for (int ry = 0; ry < ref_h; ry++) {
            int dy = y + sz + 1 + ry; if ((unsigned)dy >= LCD_H) continue;
            int sy = y + sz - 2 - ry; if ((unsigned)sy >= LCD_H) continue;
            int a = ((ref_h - ry) * 86) / ref_h;
            for (int xx = 0; xx < sz; xx++) {
                int dx = x + xx; if ((unsigned)dx >= LCD_W) continue;
                g_fb[dy][dx] = blend565(g_fb[dy][dx], g_fb[sy][dx], a);
            }
        }
    }
}

void gfx_classic_album_art_img(int x, int y, int sz, const uint16_t *src, int src_sz, uint32_t seed, int with_reflection)
{
    if (!src || src_sz <= 0) {
        gfx_classic_album_art(x, y, sz, seed, with_reflection);
        return;
    }
    for (int yy = 0; yy < sz; yy++) {
        int dy = y + yy; if ((unsigned)dy >= LCD_H) continue;
        int sy = (yy * src_sz) / (sz ? sz : 1);
        const uint16_t *srow = src + sy * src_sz;
        for (int xx = 0; xx < sz; xx++) {
            int dx = x + xx; if ((unsigned)dx >= LCD_W) continue;
            int sx = (xx * src_sz) / (sz ? sz : 1);
            uint16_t col = srow[sx];
            /* Subtle authentic 2009 jewel-case diagonal glass highlight */
            if (yy * 2 + xx < sz) {
                int sh = ((sz - (yy * 2 + xx)) * 26) / sz;
                col = blend565(col, 0xFFFF, sh);
            }
            g_fb[dy][dx] = col;
        }
    }
    uint16_t bd = g_theme.is_light ? rgb565(152, 160, 174) : rgb565(82, 92, 110);
    gfx_fill_rect(x, y, sz, 1, blend565(bd, 0xFFFF, 70));
    gfx_fill_rect(x, y + sz - 1, sz, 1, bd);
    gfx_fill_rect(x, y, 1, sz, bd);
    gfx_fill_rect(x + sz - 1, y, 1, sz, bd);

    if (with_reflection) {
        int ref_h = 26;
        for (int ry = 0; ry < ref_h; ry++) {
            int dy = y + sz + 1 + ry; if ((unsigned)dy >= LCD_H) continue;
            int sy = y + sz - 2 - ry; if ((unsigned)sy >= LCD_H) continue;
            int a = ((ref_h - ry) * 86) / ref_h;
            for (int xx = 0; xx < sz; xx++) {
                int dx = x + xx; if ((unsigned)dx >= LCD_W) continue;
                g_fb[dy][dx] = blend565(g_fb[dy][dx], g_fb[sy][dx], a);
            }
        }
    }
}

/* ============================================================================
 *  LANDSCAPE (376x240) ROTATED RENDERER FOR COVER FLOW & WIDESCREEN APPS
 *  Maps landscape (lx: 0..375, ly: 0..239) -> portrait g_fb[lx][239 - ly]
 * ============================================================================ */
void gfx_land_px(int lx, int ly, uint16_t c)
{
    if ((unsigned)lx < 376u && (unsigned)ly < 240u)
        g_fb[lx][239 - ly] = c;
}

void gfx_land_px_a(int lx, int ly, uint16_t c, int alpha)
{
    if ((unsigned)lx < 376u && (unsigned)ly < 240u)
        g_fb[lx][239 - ly] = blend565(g_fb[lx][239 - ly], c, alpha);
}

void gfx_land_rect(int lx, int ly, int lw, int lh, uint16_t c)
{
    int x0 = lx < 0 ? 0 : lx, y0 = ly < 0 ? 0 : ly;
    int x1 = lx + lw > 376 ? 376 : lx + lw;
    int y1 = ly + lh > 240 ? 240 : ly + lh;
    for (int y = y0; y < y1; y++) {
        int px = 239 - y;
        for (int x = x0; x < x1; x++)
            g_fb[x][px] = c;
    }
}

void gfx_land_rect_a(int lx, int ly, int lw, int lh, uint16_t c, int alpha)
{
    if (alpha >= 255) { gfx_land_rect(lx, ly, lw, lh, c); return; }
    if (alpha <= 0) return;
    int x0 = lx < 0 ? 0 : lx, y0 = ly < 0 ? 0 : ly;
    int x1 = lx + lw > 376 ? 376 : lx + lw;
    int y1 = ly + lh > 240 ? 240 : ly + lh;
    for (int y = y0; y < y1; y++) {
        int px = 239 - y;
        for (int x = x0; x < x1; x++)
            g_fb[x][px] = blend565(g_fb[x][px], c, alpha);
    }
}

void gfx_land_vgrad(int lx, int ly, int lw, int lh, uint16_t top, uint16_t bot)
{
    if (lw <= 0 || lh <= 0) return;
    int x0 = lx < 0 ? 0 : lx, y0 = ly < 0 ? 0 : ly;
    int x1 = lx + lw > 376 ? 376 : lx + lw;
    int y1 = ly + lh > 240 ? 240 : ly + lh;
    for (int y = y0; y < y1; y++) {
        int t = (lh > 1) ? ((y - ly) * 255) / (lh - 1) : 0;
        uint16_t c = blend565(top, bot, t);
        int px = 239 - y;
        for (int x = x0; x < x1; x++)
            g_fb[x][px] = c;
    }
}

void gfx_land_scrubber(int lx, int ly, int lw, int lh, int permille)
{
    if (permille < 0) permille = 0;
    if (permille > 1000) permille = 1000;
    uint16_t trk_top = g_theme.is_light ? rgb565(198, 204, 214) : rgb565(20, 24, 32);
    uint16_t trk_bot = g_theme.is_light ? rgb565(234, 238, 244) : rgb565(46, 52, 66);
    uint16_t border  = g_theme.is_light ? rgb565(146, 154, 168) : rgb565(72, 82, 100);
    gfx_land_rect(lx, ly, lw, lh, border);
    gfx_land_vgrad(lx + 1, ly + 1, lw - 2, lh - 2, trk_top, trk_bot);
    int fw = ((lw - 2) * permille) / 1000;
    if (fw > 0) {
        int mid = (lh - 2) / 2;
        gfx_land_vgrad(lx + 1, ly + 1, fw, mid, g_theme.hi_edge, g_theme.hi_top);
        gfx_land_vgrad(lx + 1, ly + 1 + mid, fw, (lh - 2) - mid, g_theme.hi_mid, g_theme.hi_bot);
    }
}

/* 3D Perspective Trapezoid Album Cover for 2009 Apple Cover Flow (Real Image or Fallback!) */
void gfx_land_cover_quad_img(int cx, int cy, int w, int h_left, int h_right,
                             const uint16_t *src, int src_sz, uint32_t seed, int with_refl)
{
    if (!src || src_sz <= 0) {
        gfx_land_cover_quad(cx, cy, w, h_left, h_right, seed, with_refl);
        return;
    }
    int x0 = cx - w / 2;
    if (w <= 2) return;
    int hmax = (h_left > h_right) ? h_left : h_right;

    for (int ix = 0; ix < w; ix++) {
        int lx = x0 + ix;
        if ((unsigned)lx >= 376u) continue;
        int col_h = h_left + ((h_right - h_left) * ix) / (w - 1);
        if (col_h < 8) col_h = 8;
        int y0 = cy - col_h / 2;
        int shade = (h_left == h_right) ? 255 : (165 + (col_h * 90) / (hmax ? hmax : 1));
        int sx = (ix * src_sz) / w;

        for (int iy = 0; iy < col_h; iy++) {
            int ly = y0 + iy;
            if ((unsigned)ly >= 240u) continue;
            int sy = (iy * src_sz) / col_h;
            uint16_t col = src[sy * src_sz + sx];

            if (shade < 255)
                col = blend565(0x0000, col, shade);

            if (iy * 2 + ix < col_h) {
                int sh = ((col_h - (iy * 2 + ix)) * 28) / col_h;
                col = blend565(col, 0xFFFF, sh);
            }
            if (ix == 0 || ix == w - 1 || iy == 0 || iy == col_h - 1)
                col = blend565(col, 0xFFFF, 78);

            gfx_land_px(lx, ly, col);

            if (with_refl && iy >= col_h - 30) {
                int ry = (col_h - 1 - iy);
                int rly = y0 + col_h + 2 + ry;
                if ((unsigned)rly < 240u) {
                    int ra = ((30 - ry) * 78) / 30;
                    gfx_land_px_a(lx, rly, col, ra);
                }
            }
        }
    }
}

/* 3D Perspective Trapezoid Album Cover for 2009 Apple Cover Flow! */
void gfx_land_cover_quad(int cx, int cy, int w, int h_left, int h_right, uint32_t seed, int with_refl)
{
    static const uint8_t PAL[][6] = {
        { 68, 92, 138,  14, 20, 32 },
        { 126, 46, 72,  24, 10, 18 },
        { 38, 114, 118, 10, 24, 30 },
        { 122, 82, 42,  24, 16, 10 },
        { 88, 62, 132,  18, 12, 30 },
        { 52, 106, 68,  12, 22, 16 },
    };
    const uint8_t *p = PAL[seed % 6];
    const AppleTileRGBA *note = &APPLE_TILES[9];
    int x0 = cx - w / 2;
    if (w <= 2) return;

    for (int ix = 0; ix < w; ix++) {
        int lx = x0 + ix;
        if ((unsigned)lx >= 376u) continue;
        int col_h = h_left + ((h_right - h_left) * ix) / (w - 1);
        if (col_h < 8) col_h = 8;
        int y0 = cy - col_h / 2;
        int nx = (ix * 255) / w;
        /* Perspective depth shading on tilted side covers */
        int shade = (h_left == h_right) ? 255 : (170 + (col_h * 85) / (h_left > h_right ? h_left : h_right));

        for (int iy = 0; iy < col_h; iy++) {
            int ly = y0 + iy;
            if ((unsigned)ly >= 240u) continue;
            int ny = (iy * 255) / col_h;
            int d = (nx + ny) >> 1;
            int cr = (((p[0] * (255 - d) + p[3] * d) >> 8) * shade) >> 8;
            int cg = (((p[1] * (255 - d) + p[4] * d) >> 8) * shade) >> 8;
            int cb = (((p[2] * (255 - d) + p[5] * d) >> 8) * shade) >> 8;

            /* 2009 glass sheen */
            if (iy * 2 + ix < col_h) {
                int sh = ((col_h - (iy * 2 + ix)) * 42) / col_h;
                cr += sh; cg += sh; cb += sh;
            }
            uint16_t col = rgb565(cr, cg, cb);

            /* Sample silver beamed music note onto 3D album sleeve! */
            int tx = (ix * APPLE_TILE_SZ) / w;
            int ty = (iy * APPLE_TILE_SZ) / col_h;
            uint8_t na = note->alpha[ty * APPLE_TILE_SZ + tx];
            if (na)
                col = blend565(col, note->rgb565[ty * APPLE_TILE_SZ + tx], (na * shade) >> 8);

            /* Crisp metallic 1px jewel case rim */
            if (ix == 0 || ix == w - 1 || iy == 0 || iy == col_h - 1)
                col = blend565(col, 0xFFFF, 80);

            gfx_land_px(lx, ly, col);

            /* Glossy 2009 Cover Flow floor mirror reflection! */
            if (with_refl && iy >= col_h - 30) {
                int ry = (col_h - 1 - iy);
                int rly = y0 + col_h + 2 + ry;
                if ((unsigned)rly < 240u) {
                    int ra = ((30 - ry) * 78) / 30;
                    gfx_land_px_a(lx, rly, col, ra);
                }
            }
        }
    }
}

/* ============================================================================
 *  TURKISH UTF-8 TYPOGRAPHY + STRICTLY CLIPPED SMOOTH APPLE MARQUEE
 * ============================================================================ */
static uint16_t utf8_next(const char **sp)
{
    const uint8_t *s = (const uint8_t *)(*sp);
    uint8_t c = *s++;
    uint16_t cp = '?';
    if (c < 0x80u) cp = c;
    else if ((c & 0xE0u) == 0xC0u && s[0]) {
        cp = (uint16_t)(((c & 0x1Fu) << 6) | (s[0] & 0x3Fu)); s += 1;
    } else if ((c & 0xF0u) == 0xE0u && s[0] && s[1]) {
        cp = (uint16_t)(((c & 0x0Fu) << 12) | ((s[0] & 0x3Fu) << 6) | (s[1] & 0x3Fu)); s += 2;
    } else if ((c & 0xF8u) == 0xF0u && s[0] && s[1] && s[2]) {
        s += 3; cp = '?';
    }
    *sp = (const char *)s;
    return cp;
}

static const GlyphInfo *find_glyph(const FontDef *f, uint16_t cp)
{
    int lo = 0, hi = (int)f->glyph_count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        uint16_t m = f->glyphs[mid].codepoint;
        if (m == cp) return &f->glyphs[mid];
        if (m < cp) lo = mid + 1; else hi = mid - 1;
    }
    if (cp == 0x0130) return find_glyph(f, 'I');
    if (cp == 0x0131) return find_glyph(f, 'i');
    if (cp != '?') return find_glyph(f, '?');
    return NULL;
}

int gfx_measure_text(const FontDef *f, const char *utf8)
{
    int w = 0; const char *p = utf8;
    while (*p) {
        const GlyphInfo *g = find_glyph(f, utf8_next(&p));
        if (g) w += g->advance;
    }
    return w;
}

static void draw_glyph_clip(const FontDef *f, int x, int y, const GlyphInfo *g,
                            uint16_t color, int alpha, int clip_x0, int clip_x1)
{
    if (!g || g->w == 0 || g->h == 0) return;
    const uint8_t *bits = &f->data[g->offset];
    int gx0 = x + g->xoff, gy0 = y + g->yoff;
    int idx = 0;
    for (int r = 0; r < g->h; r++) {
        int yy = gy0 + r;
        for (int c = 0; c < g->w; c++) {
            uint8_t byte = bits[idx >> 1];
            int a4 = (idx & 1) ? (byte & 0x0F) : (byte >> 4);
            idx++;
            if (!a4) continue;
            int xx = gx0 + c;
            if (xx >= clip_x0 && xx < clip_x1 && (unsigned)xx < LCD_W && (unsigned)yy < LCD_H) {
                int a = (a4 * alpha) / 15;
                g_fb[yy][xx] = blend565(g_fb[yy][xx], color, a);
            }
        }
    }
}

void gfx_draw_text(const FontDef *f, int x, int y, const char *utf8, uint16_t color, int alpha)
{
    int cx = x; const char *p = utf8;
    while (*p) {
        const GlyphInfo *g = find_glyph(f, utf8_next(&p));
        if (g) { draw_glyph_clip(f, cx, y, g, color, alpha, 0, LCD_W); cx += g->advance; }
    }
}

void gfx_draw_text_centered(const FontDef *f, int cx, int y, const char *utf8, uint16_t color, int alpha)
{
    gfx_draw_text(f, cx - gfx_measure_text(f, utf8) / 2, y, utf8, color, alpha);
}

void gfx_draw_text_right(const FontDef *f, int rx, int y, const char *utf8, uint16_t color, int alpha)
{
    gfx_draw_text(f, rx - gfx_measure_text(f, utf8), y, utf8, color, alpha);
}

void gfx_draw_text_clipped(const FontDef *f, int x, int y, int max_w, const char *utf8, uint16_t color, int alpha)
{
    int cx = x, limit = x + max_w;
    int ell_w = gfx_measure_text(f, "...");
    const char *p = utf8;
    while (*p) {
        const GlyphInfo *g = find_glyph(f, utf8_next(&p));
        if (!g) continue;
        if (*p && cx + g->advance + ell_w > limit) {
            gfx_draw_text(f, cx, y, "...", color, alpha);
            return;
        }
        if (cx + g->advance > limit) return;
        draw_glyph_clip(f, cx, y, g, color, alpha, x, limit);
        cx += g->advance;
    }
}

void gfx_draw_text_marquee(const FontDef *f, int x, int y, int max_w, const char *utf8,
                           uint16_t color, uint32_t now_ms, int centered)
{
    int tw = gfx_measure_text(f, utf8);
    if (tw <= max_w) {
        int dx = centered ? (x + (max_w - tw) / 2) : x;
        int cx = dx; const char *p = utf8;
        while (*p) {
            const GlyphInfo *g = find_glyph(f, utf8_next(&p));
            if (g) { draw_glyph_clip(f, cx, y, g, color, 255, x, x + max_w); cx += g->advance; }
        }
        return;
    }
    /* Smooth authentic Apple ping-pong marquee with 1.2s pause at both ends */
    int overflow = tw - max_w + 8;
    uint32_t scroll_ms = (uint32_t)overflow * 32u;
    uint32_t pause_ms = 1200u;
    uint32_t period = (scroll_ms + pause_ms) * 2u;
    uint32_t ph = period ? (now_ms % period) : 0;
    int off = 0;
    if (ph < pause_ms) off = 0;
    else if (ph < pause_ms + scroll_ms) off = (int)(((ph - pause_ms) * (uint32_t)overflow) / scroll_ms);
    else if (ph < pause_ms * 2u + scroll_ms) off = overflow;
    else off = overflow - (int)(((ph - (pause_ms * 2u + scroll_ms)) * (uint32_t)overflow) / scroll_ms);

    int cx = x - off;
    const char *p = utf8;
    while (*p) {
        const GlyphInfo *g = find_glyph(f, utf8_next(&p));
        if (g) {
            if (cx + g->advance > x && cx < x + max_w)
                draw_glyph_clip(f, cx, y, g, color, 255, x, x + max_w);
            cx += g->advance;
        }
    }
}

void gfx_land_text(const FontDef *f, int lx, int ly, const char *utf8, uint16_t col)
{
    int cx = lx; const char *p = utf8;
    while (*p) {
        const GlyphInfo *g = find_glyph(f, utf8_next(&p));
        if (!g) continue;
        if (g->w && g->h) {
            const uint8_t *bits = &f->data[g->offset];
            int gx0 = cx + g->xoff, gy0 = ly + g->yoff, idx = 0;
            for (int r = 0; r < g->h; r++) {
                for (int c = 0; c < g->w; c++) {
                    uint8_t byte = bits[idx >> 1];
                    int a4 = (idx & 1) ? (byte & 0x0F) : (byte >> 4);
                    idx++;
                    if (a4) gfx_land_px_a(gx0 + c, gy0 + r, col, (a4 * 255) / 15);
                }
            }
        }
        cx += g->advance;
    }
}

void gfx_land_text_centered(const FontDef *f, int lcx, int ly, int max_w, const char *utf8, uint16_t col)
{
    int tw = gfx_measure_text(f, utf8);
    if (tw <= max_w) {
        gfx_land_text(f, lcx - tw / 2, ly, utf8, col);
        return;
    }
    int x0 = lcx - max_w / 2, cx = x0, ell_w = gfx_measure_text(f, "...");
    const char *p = utf8;
    while (*p) {
        const GlyphInfo *g = find_glyph(f, utf8_next(&p));
        if (!g) continue;
        if (*p && cx + g->advance + ell_w > x0 + max_w) {
            gfx_land_text(f, cx, ly, "...", col);
            return;
        }
        if (cx + g->advance > x0 + max_w) return;
        if (g->w && g->h) {
            const uint8_t *bits = &f->data[g->offset];
            int gx0 = cx + g->xoff, gy0 = ly + g->yoff, idx = 0;
            for (int r = 0; r < g->h; r++) {
                for (int c = 0; c < g->w; c++) {
                    uint8_t byte = bits[idx >> 1];
                    int a4 = (idx & 1) ? (byte & 0x0F) : (byte >> 4);
                    idx++;
                    if (a4) gfx_land_px_a(gx0 + c, gy0 + r, col, (a4 * 255) / 15);
                }
            }
        }
        cx += g->advance;
    }
}

/* ============================================================================
 *  CRISP 2009 APPLE VECTOR SYMBOLS
 * ============================================================================ */
void gfx_draw_chevron(int cx, int cy, int dir, uint16_t col, int alpha)
{
    int s = 4;
    if (dir < 0) {
        gfx_draw_line_aa(cx + 2, cy - s, cx - 2, cy, col, alpha);
        gfx_draw_line_aa(cx + 3, cy - s, cx - 1, cy, col, alpha);
        gfx_draw_line_aa(cx - 2, cy, cx + 2, cy + s, col, alpha);
        gfx_draw_line_aa(cx - 1, cy, cx + 3, cy + s, col, alpha);
    } else {
        gfx_draw_line_aa(cx - 2, cy - s, cx + 2, cy, col, alpha);
        gfx_draw_line_aa(cx - 3, cy - s, cx + 1, cy, col, alpha);
        gfx_draw_line_aa(cx + 2, cy, cx - 2, cy + s, col, alpha);
        gfx_draw_line_aa(cx + 1, cy, cx - 3, cy + s, col, alpha);
    }
}

void gfx_draw_lock_glyph(int cx, int cy, uint16_t col)
{
    gfx_fill_round_rect(cx - 4, cy - 1, 9, 7, 1, col, 240);
    gfx_stroke_circle_aa(cx, cy - 2, 3, 1, col, 220);
}

void gfx_draw_play_glyph(int cx, int cy, int size, uint16_t col)
{
    for (int dy = -size; dy <= size; dy++) {
        int ady = dy < 0 ? -dy : dy;
        int len = (size - ady) * 2 + 1;
        gfx_fill_rect_alpha(cx - size + 1, cy + dy, len, 1, col, 245);
    }
}

void gfx_draw_pause_glyph(int cx, int cy, int size, uint16_t col)
{
    int bw = size / 2; if (bw < 2) bw = 2;
    gfx_fill_rect_alpha(cx - bw - 1, cy - size, bw, size * 2 + 1, col, 245);
    gfx_fill_rect_alpha(cx + 2,      cy - size, bw, size * 2 + 1, col, 245);
}

void gfx_draw_speaker_glyph(int cx, int cy, uint16_t col)
{
    gfx_fill_rect_alpha(cx - 6, cy - 2, 3, 5, col, 245);
    for (int i = 0; i < 4; i++)
        gfx_fill_rect_alpha(cx - 3 + i, cy - 2 - i, 1, 5 + i * 2, col, 245);
    gfx_draw_line_aa(cx + 3, cy - 2, cx + 3, cy + 2, col, 225);
    gfx_draw_line_aa(cx + 5, cy - 4, cx + 5, cy + 4, col, 185);
}

void gfx_draw_battery(int x, int y, int percent, int charging, int is_light)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    uint16_t bd = is_light ? rgb565(68, 74, 84) : rgb565(178, 188, 206);
    uint16_t bg = is_light ? rgb565(224, 228, 234) : rgb565(18, 22, 30);
    gfx_fill_rect(x, y, 23, 12, bd);
    gfx_fill_rect(x + 1, y + 1, 21, 10, bg);
    gfx_fill_rect(x + 23, y + 3, 2, 6, bd);

    int fw = (19 * percent) / 100;
    if (fw < 2 && percent > 0) fw = 2;
    uint16_t hi  = (percent <= 20 && !charging) ? rgb565(255, 138, 128) : rgb565(142, 246, 158);
    uint16_t mid = (percent <= 20 && !charging) ? rgb565(235, 52, 44)   : rgb565(56, 206, 82);
    uint16_t bot = (percent <= 20 && !charging) ? rgb565(168, 26, 20)   : rgb565(24, 132, 46);
    if (fw > 0) {
        gfx_fill_vgrad(x + 2, y + 2, fw, 4, hi, mid);
        gfx_fill_vgrad(x + 2, y + 6, fw, 4, mid, bot);
    }
    if (charging) {
        gfx_draw_line_aa(x + 12, y + 2, x + 9,  y + 6, 0xFFFF, 255);
        gfx_draw_line_aa(x + 9,  y + 6, x + 13, y + 6, 0xFFFF, 255);
        gfx_draw_line_aa(x + 13, y + 6, x + 10, y + 9, 0xFFFF, 255);
    }
}
