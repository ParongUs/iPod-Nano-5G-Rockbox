#ifndef LIQUID27_GFX_H
#define LIQUID27_GFX_H

#include <stdint.h>
#include "hal.h"
#include "fonts.h"
#include "apple_tiles.h"

static inline uint16_t rgb565(int r, int g, int b)
{
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static inline uint16_t blend565(uint16_t dst, uint16_t src, int alpha)
{
    if (alpha <= 0) return dst;
    if (alpha >= 255) return src;
    int sr = (src >> 11) & 0x1F, sg = (src >> 5) & 0x3F, sb = src & 0x1F;
    int dr = (dst >> 11) & 0x1F, dg = (dst >> 5) & 0x3F, db = dst & 0x1F;
    int inv = 256 - alpha;
    int r = (sr * alpha + dr * inv) >> 8;
    int g = (sg * alpha + dg * inv) >> 8;
    int b = (sb * alpha + db * inv) >> 8;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

typedef struct {
    uint16_t bg;
    uint16_t split_top;
    uint16_t split_bot;
    uint16_t split_div;
    uint16_t bar_top;
    uint16_t bar_mid;
    uint16_t bar_bot;
    uint16_t bar_line;
    uint16_t bar_text;
    uint16_t text;
    uint16_t text_dim;
    uint16_t row_line;
    uint16_t hi_top;
    uint16_t hi_mid;
    uint16_t hi_bot;
    uint16_t hi_edge;
    uint16_t accent;
    int      is_light;
} ClassicTheme;

void gfx_set_classic_theme(int mode, int hi_idx);
const ClassicTheme *gfx_get_theme(void);

/* Live Adjustable Typography (Size: 0=Small, 1=Normal, 2=Large; Bold: 0=Thin, 1=Bold) */
void gfx_set_ui_font(int size_idx, int bold);
const FontDef *gfx_ui_font(void);

/* ---- Core Primitives (compatible with games.c!) ---- */
void gfx_blit_wallpaper(void);
void gfx_fill_rect(int x, int y, int w, int h, uint16_t c);
void gfx_fill_rect_alpha(int x, int y, int w, int h, uint16_t c, int alpha);
void gfx_fill_vgrad(int x, int y, int w, int h, uint16_t top, uint16_t bot);
void gfx_hairline(int x, int y, int w);
void gfx_fill_round_rect(int x, int y, int w, int h, int r, uint16_t c, int alpha);
void gfx_fill_circle_aa(int cx, int cy, int r, uint16_t c, int alpha);
void gfx_stroke_circle_aa(int cx, int cy, int r, int thick, uint16_t c, int alpha);
void gfx_draw_line_aa(int x0, int y0, int x1, int y1, uint16_t c, int alpha);
void gfx_draw_thick_line(int x0, int y0, int x1, int y1, int thick, uint16_t c, int alpha);

/* games.c compatibility wrappers */
void gfx_glass_panel(int x, int y, int w, int h, int r, uint16_t tint, int dark_alpha, int selected, uint16_t accent);
void gfx_glass_progress(int x, int y, int w, int h, int permille, uint16_t accent);

/* ---- 2009 Apple iPod Nano 5G Classic Skeuomorphic Widgets ---- */
void gfx_classic_topbar(const char *title, int bat_pct, int charging, int hold_locked, int play_state);
void gfx_classic_selbar(int x, int y, int w, int h);
void gfx_classic_scrollbar(int y_top, int height, int scroll, int vis, int total);
void gfx_classic_scrubber(int x, int y, int w, int h, int permille);
void gfx_classic_spotlight(int x0, int y0, int w, int h, int cx, int cy);
void gfx_classic_tile(int cx, int cy, int tile_idx, int with_reflection);
void gfx_classic_album_art(int x, int y, int sz, uint32_t seed, int with_reflection);
void gfx_classic_album_art_img(int x, int y, int sz, const uint16_t *src, int src_sz, uint32_t seed, int with_reflection);

/* ---- Landscape (376x240) Rotated Primitives for Cover Flow & Widescreen ---- */
void gfx_land_px(int lx, int ly, uint16_t c);
void gfx_land_px_a(int lx, int ly, uint16_t c, int alpha);
void gfx_land_rect(int lx, int ly, int lw, int lh, uint16_t c);
void gfx_land_rect_a(int lx, int ly, int lw, int lh, uint16_t c, int alpha);
void gfx_land_vgrad(int lx, int ly, int lw, int lh, uint16_t top, uint16_t bot);
void gfx_land_scrubber(int lx, int ly, int lw, int lh, int permille);
void gfx_land_text(const FontDef *f, int lx, int ly, const char *utf8, uint16_t col);
void gfx_land_text_centered(const FontDef *f, int lcx, int ly, int max_w, const char *utf8, uint16_t col);
void gfx_land_cover_quad(int cx, int cy, int w, int h_left, int h_right, uint32_t seed, int with_refl);
void gfx_land_cover_quad_img(int cx, int cy, int w, int h_left, int h_right, const uint16_t *src, int src_sz, uint32_t seed, int with_refl);

/* ---- Turkish UTF-8 Typography + Clipped Smooth Apple Marquee ---- */
int  gfx_measure_text(const FontDef *f, const char *utf8);
void gfx_draw_text(const FontDef *f, int x, int y, const char *utf8, uint16_t color, int alpha);
void gfx_draw_text_centered(const FontDef *f, int cx, int y, const char *utf8, uint16_t color, int alpha);
void gfx_draw_text_right(const FontDef *f, int rx, int y, const char *utf8, uint16_t color, int alpha);
void gfx_draw_text_clipped(const FontDef *f, int x, int y, int max_w, const char *utf8, uint16_t color, int alpha);
void gfx_draw_text_marquee(const FontDef *f, int x, int y, int max_w, const char *utf8,
                           uint16_t color, uint32_t now_ms, int centered);

/* ---- Crisp Vector UI Symbols ---- */
void gfx_draw_chevron(int cx, int cy, int dir, uint16_t col, int alpha);
void gfx_draw_lock_glyph(int cx, int cy, uint16_t col);
void gfx_draw_play_glyph(int cx, int cy, int size, uint16_t col);
void gfx_draw_pause_glyph(int cx, int cy, int size, uint16_t col);
void gfx_draw_speaker_glyph(int cx, int cy, uint16_t col);
void gfx_draw_battery(int x, int y, int percent, int charging, int is_light);

#endif
