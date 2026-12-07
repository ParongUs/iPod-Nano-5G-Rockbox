#include "ipod_games.h"
#include "gfx.h"
#include <string.h>

/* ============================================================================
 *  ORIGINAL APPLE iPOD CLICK WHEEL GAMES SUITE (2009 CLASSIC DARK)
 *    1. Vortex          - 360-deg 3D Click Wheel Tunnel Brick-Breaker
 *    2. Klondike        - Original 52-card iPod Solitaire
 *    3. Maze            - Real LIS331DLM Accelerometer Marble Labyrinth
 *    4. Music Quiz      - Original iPod Song Quiz using your real MP3 library
 *  Plus real .ipg / iPod_Control/Games_RO package inspector!
 * ============================================================================ */

static int      g_ig_id      = 0;
static int      g_ig_paused  = 0;
static int      g_ig_over    = 0;
static int      g_ig_won     = 0;
static uint32_t g_ig_last_ms = 0;
static uint32_t g_ig_rng     = 0x7A2E91C5u;

static inline const char *LT(int lang, const char *tr, const char *en)
{
    return (lang == LANG_EN) ? en : tr;
}

static uint32_t irng(void)
{
    uint32_t x = g_ig_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return (g_ig_rng = x ? x : 1u);
}

static void iu32(char *dst, uint32_t v)
{
    char tmp[12]; int n = 0;
    if (v == 0) { dst[0] = '0'; dst[1] = 0; return; }
    while (v && n < 11) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; }
    for (int i = 0; i < n; i++) dst[i] = tmp[n - 1 - i];
    dst[n] = 0;
}

static void iscat(char *dst, int cap, const char *src)
{
    int i = 0;
    while (dst[i] && i < cap - 1) i++;
    int j = 0;
    while (src[j] && i < cap - 1) dst[i++] = src[j++];
    dst[i] = 0;
}

static void icopy(char *dst, int cap, const char *src)
{
    int i = 0;
    while (src && src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}

/* 64-entry fixed-point sin/cos table (Q8, range -256..+256) for Vortex 360-deg 3D tunnel */
static const int16_t SIN64[64] = {
       0,   25,   50,   74,   98,  121,  142,  162,
     181,  198,  213,  226,  237,  245,  251,  255,
     256,  255,  251,  245,  237,  226,  213,  198,
     181,  162,  142,  121,   98,   74,   50,   25,
       0,  -25,  -50,  -74,  -98, -121, -142, -162,
    -181, -198, -213, -226, -237, -245, -251, -255,
    -256, -255, -251, -245, -237, -226, -213, -198,
    -181, -162, -142, -121,  -98,  -74,  -50,  -25
};
static inline int isin64(int a) { return SIN64[a & 63]; }
static inline int icos64(int a) { return SIN64[(a + 16) & 63]; }

static void gfx_stroke_round_rect(int x, int y, int w, int h, int r, uint16_t c, int alpha)
{
    int rr = (r > 2) ? 2 : r;
    gfx_fill_rect_alpha(x + rr, y, w - rr * 2, 1, c, alpha);
    gfx_fill_rect_alpha(x + rr, y + h - 1, w - rr * 2, 1, c, alpha);
    gfx_fill_rect_alpha(x, y + rr, 1, h - rr * 2, c, alpha);
    gfx_fill_rect_alpha(x + w - 1, y + rr, 1, h - rr * 2, c, alpha);
}

static void draw_game_hdr(const char *title, uint32_t score, int extra_lbl_val, const char *extra_tag, uint16_t accent)
{
    gfx_fill_vgrad(0, 0, LCD_W, 38, rgb565(28, 32, 42), rgb565(12, 14, 20));
    gfx_fill_rect(0, 38, LCD_W, 1, rgb565(64, 72, 88));
    gfx_draw_text(&font_ui_sm_bold, 8, 5, title, 0xFFFF, 255);
    char buf[24], nb[12];
    iu32(nb, score);
    strcpy(buf, "SKOR "); iscat(buf, sizeof(buf), nb);
    gfx_draw_text_right(&font_ui_sm_bold, LCD_W - 8, 5, buf, accent, 255);
    if (extra_tag) {
        strcpy(buf, extra_tag);
        if (extra_lbl_val >= 0) {
            iu32(nb, (uint32_t)extra_lbl_val);
            iscat(buf, sizeof(buf), " ");
            iscat(buf, sizeof(buf), nb);
        }
        gfx_draw_text(&font_micro, 8, 23, buf, rgb565(172, 184, 204), 235);
    }
}

static void draw_pause_overlay(int lang, uint16_t accent, uint32_t score)
{
    gfx_fill_rect_alpha(20, 126, LCD_W - 40, 124, rgb565(10, 12, 18), 238);
    gfx_stroke_round_rect(20, 126, LCD_W - 40, 124, 10, accent, 235);
    const char *hdr = g_ig_won  ? LT(lang, "TEBRİKLER!", "YOU WIN!")
                    : g_ig_over ? LT(lang, "OYUN BİTTİ", "GAME OVER")
                                : LT(lang, "DURAKLATILDI", "PAUSED");
    gfx_draw_text_centered(&font_title, LCD_W / 2, 142, hdr, 0xFFFF, 255);
    char sb[28], nb[12];
    strcpy(sb, LT(lang, "Skor: ", "Score: "));
    iu32(nb, score); iscat(sb, sizeof(sb), nb);
    gfx_draw_text_centered(&font_ui_md_bold, LCD_W / 2, 174, sb, accent, 255);
    gfx_draw_text_centered(&font_micro, LCD_W / 2, 206,
        (g_ig_over || g_ig_won) ? LT(lang, "Select: Tekrar Oyna", "Select: Play Again")
                                : LT(lang, "Select: Devam Et", "Select: Resume"),
        rgb565(220, 228, 240), 250);
    gfx_draw_text_centered(&font_micro, LCD_W / 2, 224,
        LT(lang, "Menu: Oyunlara Dön", "Menu: Exit to Games"), rgb565(152, 164, 182), 230);
}

/* ============================================================================
 *  1. VORTEX — Apple's Iconic 360-deg 3D Click Wheel Tunnel Brick-Breaker!
 * ============================================================================ */
#define VX_SEGS  8
#define VX_RINGS 5

static int      vx_pad_ang = 0;    /* 0..63 (full 360-deg ring) */
static int      vx_ball_a  = 0;    /* Q4 angle (0..1023 -> 0..63) */
static int      vx_ball_va = 0;    /* angular velocity */
static int      vx_ball_z  = 0;    /* Q4 depth (0 = outer rim, 4096 = deep core) */
static int      vx_ball_vz = 0;
static int      vx_attached = 1;
static int      vx_lives   = 3;
static int      vx_level   = 1;
static int      vx_combo   = 0;
static uint32_t vx_score   = 0;
static uint8_t  vx_bricks[VX_RINGS][VX_SEGS]; /* 0=empty, 1..4=color, 5=armor(2-hit), 6=bomb */

static void vx_load_level(int lvl)
{
    vx_level = lvl;
    vx_attached = 1;
    vx_combo = 0;
    for (int r = 0; r < VX_RINGS; r++) {
        for (int s = 0; s < VX_SEGS; s++) {
            uint8_t v = 0;
            if (r >= 1) {
                int pat = (lvl - 1) % 4;
                if (pat == 0)      v = (uint8_t)(1 + ((r + s) % 4));
                else if (pat == 1) v = ((r + s) & 1) ? (uint8_t)(1 + (r % 4)) : 5;
                else if (pat == 2) v = (s % 2 == 0 || r == 4) ? (uint8_t)(1 + (s % 4)) : 0;
                else               v = (r == 2 && (s & 1)) ? 6 : (uint8_t)(1 + ((r * 2 + s) % 4));
                if (r == 4 && (s == 2 || s == 6)) v = 6; /* explosive ring nodes */
                if (lvl >= 2 && r == 1 && (s & 1)) v = 5; /* armored rim */
            }
            vx_bricks[r][s] = v;
        }
    }
}

static void vx_init(void)
{
    vx_pad_ang = 16;
    vx_lives = 3;
    vx_score = 0;
    vx_load_level(1);
}

static int vx_count_bricks(void)
{
    int n = 0;
    for (int r = 0; r < VX_RINGS; r++)
        for (int s = 0; s < VX_SEGS; s++)
            if (vx_bricks[r][s]) n++;
    return n;
}

static void vx_tick(const InputState *in)
{
    if (in->scroll != 0) vx_pad_ang = (vx_pad_ang + in->scroll * 2 + 640) & 63;
    if (in->held & BTN_RIGHT) vx_pad_ang = (vx_pad_ang + 2) & 63;
    if (in->held & BTN_LEFT)  vx_pad_ang = (vx_pad_ang + 62) & 63;

    if (vx_attached) {
        vx_ball_a = vx_pad_ang << 4;
        vx_ball_z = 220;
        if (in->pressed & (BTN_SELECT | BTN_PLAY)) {
            vx_attached = 0;
            vx_ball_vz  = 78 + vx_level * 8;
            vx_ball_va  = ((int)(irng() & 1) ? 14 : -14);
        }
        return;
    }

    vx_ball_a = (vx_ball_a + vx_ball_va + 1024) & 1023;
    vx_ball_z += vx_ball_vz;

    /* Bounce off deep tunnel core */
    if (vx_ball_z >= 3700) {
        vx_ball_z = 3700;
        if (vx_ball_vz > 0) vx_ball_vz = -vx_ball_vz;
    }

    /* Check brick collision across 5 depth rings (z = 800..3600) */
    int ring = (vx_ball_z - 700) / 580;
    int seg  = ((vx_ball_a >> 4) / (64 / VX_SEGS)) & (VX_SEGS - 1);
    if (ring >= 0 && ring < VX_RINGS) {
        uint8_t b = vx_bricks[ring][seg];
        if (b != 0) {
            if (b == 5) {
                vx_bricks[ring][seg] = 2;
                vx_score += 40;
            } else if (b == 6) {
                /* Explosive bomb brick clears neighbors in tunnel! */
                vx_bricks[ring][seg] = 0;
                vx_bricks[ring][(seg + 1) & 7] = 0;
                vx_bricks[ring][(seg + 7) & 7] = 0;
                if (ring > 0) vx_bricks[ring - 1][seg] = 0;
                if (ring + 1 < VX_RINGS) vx_bricks[ring + 1][seg] = 0;
                vx_score += 250;
            } else {
                vx_bricks[ring][seg] = 0;
                vx_combo++;
                vx_score += (uint32_t)(50 + vx_combo * 15);
            }
            vx_ball_vz = -vx_ball_vz;
            vx_ball_va += ((int)(irng() % 9) - 4);
            if (vx_ball_va > 26) vx_ball_va = 26;
            if (vx_ball_va < -26) vx_ball_va = -26;
            if (vx_count_bricks() == 0) {
                vx_score += 500;
                vx_load_level(vx_level + 1);
                return;
            }
        }
    }

    /* Outer rim paddle catch check (z <= 220) */
    if (vx_ball_z <= 220 && vx_ball_vz < 0) {
        int ba = (vx_ball_a >> 4) & 63;
        int diff = ba - vx_pad_ang;
        if (diff > 32) diff -= 64;
        if (diff < -32) diff += 64;
        if (diff >= -7 && diff <= 7) {
            vx_ball_z = 230;
            vx_ball_vz = -vx_ball_vz;
            if (vx_ball_vz < 125) vx_ball_vz += 3;
            vx_ball_va = diff * 4;
            vx_combo = 0;
        } else if (vx_ball_z <= 40) {
            vx_lives--;
            if (vx_lives <= 0) {
                g_ig_over = 1;
            } else {
                vx_attached = 1;
                vx_combo = 0;
            }
        }
    }
}

static uint16_t vx_brick_col(uint8_t b)
{
    switch (b) {
    case 1: return rgb565(48, 198, 255);  /* Electric Cyan */
    case 2: return rgb565(92, 236, 128);  /* Neon Emerald */
    case 3: return rgb565(252, 186, 48);  /* Warm Gold */
    case 4: return rgb565(242, 76, 168);  /* Apple Magenta */
    case 5: return rgb565(194, 204, 218); /* Steel Armor */
    case 6: return rgb565(255, 68, 56);   /* Explosive Core */
    default: return 0;
    }
}

static void vx_render_core(int cx, int cy, int max_r, int lang, uint16_t accent, int landscape)
{
    /* Radial 3D depth rings & perspective tunnel spokes */
    static const int RING_R[6] = { 100, 82, 66, 52, 39, 26 }; /* % of max_r */
    for (int r = 0; r < 6; r++) {
        int rad = (max_r * RING_R[r]) / 100;
        gfx_stroke_circle_aa(cx, cy, rad, 1, rgb565(24 + (5 - r) * 6, 36 + (5 - r) * 8, 58 + (5 - r) * 10), 210);
    }
    for (int s = 0; s < VX_SEGS; s++) {
        int a = s * (64 / VX_SEGS);
        int r0 = (max_r * 26) / 100;
        int x0 = cx + (icos64(a) * r0) / 256;
        int y0 = cy + (isin64(a) * r0) / 256;
        int x1 = cx + (icos64(a) * max_r) / 256;
        int y1 = cy + (isin64(a) * max_r) / 256;
        gfx_draw_thick_line(x0, y0, x1, y1, 1, rgb565(32, 46, 68), 160);
    }

    /* Draw 3D depth bricks (back-to-front so nearer rings pop over deeper rings!) */
    for (int r = VX_RINGS - 1; r >= 0; r--) {
        int rad_in  = (max_r * RING_R[r + 1]) / 100;
        int rad_out = (max_r * RING_R[r]) / 100;
        int rad_mid = (rad_in + rad_out) / 2;
        int thick   = (rad_out - rad_in) - 3;
        if (thick < 3) thick = 3;
        for (int s = 0; s < VX_SEGS; s++) {
            uint8_t b = vx_bricks[r][s];
            if (!b) continue;
            uint16_t col = vx_brick_col(b);
            int a0 = s * 8 + 1;
            int a1 = s * 8 + 7;
            int px0 = cx + (icos64(a0) * rad_mid) / 256;
            int py0 = cy + (isin64(a0) * rad_mid) / 256;
            int px1 = cx + (icos64(a1) * rad_mid) / 256;
            int py1 = cy + (isin64(a1) * rad_mid) / 256;
            gfx_draw_thick_line(px0, py0, px1, py1, thick, col, 245);
            gfx_draw_thick_line(px0, py0, px1, py1, 1, 0xFFFF, 110);
        }
    }

    /* 360-deg Orbiting Glossy Metallic Paddle on Outer Rim! */
    int pr = (max_r * 97) / 100;
    for (int da = -5; da <= 4; da++) {
        int a0 = (vx_pad_ang + da) & 63;
        int a1 = (vx_pad_ang + da + 1) & 63;
        int x0 = cx + (icos64(a0) * pr) / 256;
        int y0 = cy + (isin64(a0) * pr) / 256;
        int x1 = cx + (icos64(a1) * pr) / 256;
        int y1 = cy + (isin64(a1) * pr) / 256;
        gfx_draw_thick_line(x0, y0, x1, y1, 6, accent, 255);
        gfx_draw_thick_line(x0, y0, x1, y1, 2, 0xFFFF, 180);
    }

    /* 3D Perspective Energy Ball (scales smaller as it travels deeper into tunnel!) */
    int bz_pct = 96 - ((vx_ball_z * 70) / 3800);
    if (bz_pct < 24) bz_pct = 24;
    int br = (max_r * bz_pct) / 100;
    int ba = (vx_ball_a >> 4) & 63;
    int bx = cx + (icos64(ba) * br) / 256;
    int by = cy + (isin64(ba) * br) / 256;
    int bsz = 2 + (bz_pct / 26);
    gfx_fill_circle_aa(bx, by, bsz + 2, rgb565(92, 210, 255), 95);
    gfx_fill_circle_aa(bx, by, bsz, 0xFFFF, 255);

    if (!landscape) {
        /* Bottom HUD: Lives + Level + Click Wheel hint */
        char lv[24], nb[12];
        strcpy(lv, LT(lang, "SEVİYE ", "LEVEL "));
        iu32(nb, (uint32_t)vx_level); iscat(lv, sizeof(lv), nb);
        gfx_draw_text(&font_ui_sm_bold, 12, LCD_H - 34, lv, rgb565(200, 212, 230), 255);
        for (int i = 0; i < vx_lives; i++)
            gfx_fill_circle_aa(LCD_W - 18 - i * 16, LCD_H - 28, 5, rgb565(250, 72, 76), 255);
        gfx_draw_text_centered(&font_micro, LCD_W / 2, LCD_H - 14,
            vx_attached ? LT(lang, "Select: Fırlat • Tekerlek: 360° Döndür", "Select: Launch • Wheel: 360° Spin")
                        : LT(lang, "Tekerlek: 360° Döndür • Menu: Duraklat", "Wheel: 360° Orbit • Menu: Pause"),
            rgb565(138, 150, 170), 230);
    }
}

/* ============================================================================
 *  2. KLONDIKE SOLITAIRE — Authentic Original 52-Card Apple iPod Solitaire!
 * ============================================================================ */
/* Card byte encoding: rank = (c & 0x0F) [1=A..13=K], suit = ((c >> 4) & 3) [0=S,1=H,2=D,3=C], bit7 = face-up */
#define C_RANK(c)  ((c) & 0x0Fu)
#define C_SUIT(c)  (((c) >> 4) & 0x03u)
#define C_RED(c)   (C_SUIT(c) == 1u || C_SUIT(c) == 2u)
#define C_UP(c)    (((c) & 0x80u) != 0u)

static uint8_t  kl_stock[24];
static int      kl_stock_n = 0;
static uint8_t  kl_waste[24];
static int      kl_waste_n = 0;
static uint8_t  kl_found[4][13];
static int      kl_found_n[4];
static uint8_t  kl_tab[7][20];
static int      kl_tab_n[7];
/* Cursor slots: 0=Stock, 1=Waste, 2..8=Tableau 0..6, 9..12=Found 0..3 */
static int      kl_cur = 2;
static int      kl_sel_slot = -1;
static int      kl_sel_idx  = 0;
static uint32_t kl_score    = 0;
static int      kl_moves    = 0;

static void kl_init(void)
{
    uint8_t deck[52];
    int k = 0;
    for (int s = 0; s < 4; s++)
        for (int r = 1; r <= 13; r++)
            deck[k++] = (uint8_t)((s << 4) | r);
    /* Fisher-Yates shuffle */
    for (int i = 51; i > 0; i--) {
        int j = (int)(irng() % (uint32_t)(i + 1));
        uint8_t t = deck[i]; deck[i] = deck[j]; deck[j] = t;
    }

    int p = 0;
    for (int col = 0; col < 7; col++) {
        kl_tab_n[col] = col + 1;
        for (int r = 0; r <= col; r++) {
            uint8_t c = deck[p++];
            if (r == col) c |= 0x80u; /* top card face-up */
            kl_tab[col][r] = c;
        }
    }
    kl_stock_n = 0;
    while (p < 52) kl_stock[kl_stock_n++] = deck[p++];
    kl_waste_n = 0;
    for (int f = 0; f < 4; f++) kl_found_n[f] = 0;
    kl_cur = 2;
    kl_sel_slot = -1;
    kl_sel_idx = 0;
    kl_score = 0;
    kl_moves = 0;
}

static int kl_try_auto_foundation(uint8_t card)
{
    int suit = (int)C_SUIT(card);
    int rank = (int)C_RANK(card);
    if (kl_found_n[suit] == rank - 1) {
        kl_found[suit][kl_found_n[suit]++] = card | 0x80u;
        kl_score += 15;
        kl_moves++;
        int tot = kl_found_n[0] + kl_found_n[1] + kl_found_n[2] + kl_found_n[3];
        if (tot >= 52) g_ig_won = 1;
        return 1;
    }
    return 0;
}

static void kl_draw_stock(void)
{
    kl_sel_slot = -1;
    if (kl_stock_n > 0) {
        kl_waste[kl_waste_n++] = kl_stock[--kl_stock_n] | 0x80u;
        kl_moves++;
    } else if (kl_waste_n > 0) {
        while (kl_waste_n > 0)
            kl_stock[kl_stock_n++] = kl_waste[--kl_waste_n] & 0x7Fu;
        kl_moves++;
    }
}

static int kl_can_place_tab(uint8_t card, int dst_col)
{
    int dn = kl_tab_n[dst_col];
    if (dn == 0) return C_RANK(card) == 13; /* King on empty column */
    uint8_t top = kl_tab[dst_col][dn - 1];
    if (!C_UP(top)) return 0;
    return (C_RED(card) != C_RED(top)) && (C_RANK(card) + 1 == C_RANK(top));
}

static void kl_flip_top_tab(int col)
{
    int n = kl_tab_n[col];
    if (n > 0 && !C_UP(kl_tab[col][n - 1])) {
        kl_tab[col][n - 1] |= 0x80u;
        kl_score += 5;
    }
}

static void kl_tick(const InputState *in)
{
    if (in->scroll != 0) kl_cur = (kl_cur + in->scroll + 130) % 13;
    if (in->pressed & BTN_RIGHT) kl_cur = (kl_cur + 1) % 13;
    if (in->pressed & BTN_LEFT)  kl_cur = (kl_cur + 12) % 13;
    if (in->pressed & BTN_PLAY)  { kl_draw_stock(); return; }

    if (!(in->pressed & BTN_SELECT)) return;

    if (kl_cur == 0) {
        kl_draw_stock();
        return;
    }

    /* No selection yet -> try auto-foundation or pick up! */
    if (kl_sel_slot < 0) {
        if (kl_cur == 1) {
            if (kl_waste_n <= 0) return;
            uint8_t top = kl_waste[kl_waste_n - 1];
            if (kl_try_auto_foundation(top)) { kl_waste_n--; return; }
            kl_sel_slot = 1;
            kl_sel_idx  = kl_waste_n - 1;
        } else if (kl_cur >= 2 && kl_cur <= 8) {
            int col = kl_cur - 2;
            int n = kl_tab_n[col];
            if (n <= 0) return;
            uint8_t top = kl_tab[col][n - 1];
            if (kl_try_auto_foundation(top)) {
                kl_tab_n[col]--;
                kl_flip_top_tab(col);
                return;
            }
            /* Pick up topmost face-up run in this column */
            int first_up = n - 1;
            while (first_up > 0 && C_UP(kl_tab[col][first_up - 1])) first_up--;
            kl_sel_slot = kl_cur;
            kl_sel_idx  = first_up;
        }
        return;
    }

    /* Already holding a card/stack! */
    if (kl_cur == kl_sel_slot) {
        /* Cycle deeper card within same tableau column, or cancel */
        if (kl_sel_slot >= 2 && kl_sel_slot <= 8) {
            int col = kl_sel_slot - 2;
            if (kl_sel_idx + 1 < kl_tab_n[col]) {
                kl_sel_idx++;
                return;
            }
        }
        kl_sel_slot = -1;
        return;
    }

    /* Attempt drop onto Foundation (9..12) */
    if (kl_cur >= 9 && kl_cur <= 12) {
        if (kl_sel_slot == 1 && kl_waste_n > 0) {
            if (kl_try_auto_foundation(kl_waste[kl_waste_n - 1])) kl_waste_n--;
        } else if (kl_sel_slot >= 2 && kl_sel_slot <= 8) {
            int scol = kl_sel_slot - 2;
            if (kl_sel_idx == kl_tab_n[scol] - 1) {
                if (kl_try_auto_foundation(kl_tab[scol][kl_sel_idx])) {
                    kl_tab_n[scol]--;
                    kl_flip_top_tab(scol);
                }
            }
        }
        kl_sel_slot = -1;
        return;
    }

    /* Attempt drop onto Tableau column (2..8) */
    if (kl_cur >= 2 && kl_cur <= 8) {
        int dcol = kl_cur - 2;
        if (kl_sel_slot == 1 && kl_waste_n > 0) {
            uint8_t c = kl_waste[kl_waste_n - 1];
            if (kl_can_place_tab(c, dcol) && kl_tab_n[dcol] < 20) {
                kl_tab[dcol][kl_tab_n[dcol]++] = c;
                kl_waste_n--;
                kl_score += 5; kl_moves++;
            }
        } else if (kl_sel_slot >= 2 && kl_sel_slot <= 8) {
            int scol = kl_sel_slot - 2;
            uint8_t lead = kl_tab[scol][kl_sel_idx];
            int cnt = kl_tab_n[scol] - kl_sel_idx;
            if (kl_can_place_tab(lead, dcol) && kl_tab_n[dcol] + cnt <= 20) {
                for (int i = 0; i < cnt; i++)
                    kl_tab[dcol][kl_tab_n[dcol]++] = kl_tab[scol][kl_sel_idx + i];
                kl_tab_n[scol] = kl_sel_idx;
                kl_flip_top_tab(scol);
                kl_score += 5; kl_moves++;
            }
        }
    }
    kl_sel_slot = -1;
}

static void kl_draw_card(int x, int y, int w, int h, uint8_t card, int selected, int cursor, uint16_t accent)
{
    if (card == 0) {
        /* Empty slot outline */
        gfx_fill_round_rect(x, y, w, h, 4, rgb565(10, 34, 24), 200);
        gfx_stroke_round_rect(x, y, w, h, 4, cursor ? rgb565(255, 224, 72) : rgb565(36, 86, 62), 255);
        return;
    }
    if (!C_UP(card)) {
        /* Authentic 2009 iPod Royal-Blue Card Back */
        gfx_fill_round_rect(x, y, w, h, 4, rgb565(28, 72, 148), 255);
        gfx_fill_rect(x + 3, y + 3, w - 6, h - 6, rgb565(18, 48, 108));
        gfx_stroke_round_rect(x, y, w, h, 4, cursor ? rgb565(255, 224, 72) : rgb565(140, 178, 232), 255);
        return;
    }

    static const char *RANKS[14] = { "", "A","2","3","4","5","6","7","8","9","10","J","Q","K" };
    uint16_t fg = C_RED(card) ? rgb565(212, 26, 36) : rgb565(18, 22, 30);
    uint16_t bg = selected ? rgb565(210, 236, 255) : rgb565(248, 248, 245);
    gfx_fill_round_rect(x, y, w, h, 4, bg, 255);
    uint16_t bd = selected ? accent : (cursor ? rgb565(255, 212, 48) : rgb565(110, 118, 130));
    gfx_stroke_round_rect(x, y, w, h, 4, bd, 255);
    if (selected || cursor)
        gfx_stroke_round_rect(x + 1, y + 1, w - 2, h - 2, 3, bd, 255);

    gfx_draw_text(&font_micro, x + 3, y + 3, RANKS[C_RANK(card)], fg, 255);
    /* Crisp miniature suit emblem on top-right + bold suit emblem in card center */
    int locs[2][2] = { { x + w - 9, y + 4 }, { x + w / 2 - 4, y + h / 2 - 1 } };
    int nloc = (h >= 34) ? 2 : 1;
    for (int li = 0; li < nloc; li++) {
        int sx = locs[li][0], sy = locs[li][1];
        if (C_SUIT(card) == 1) { /* Heart */
            gfx_fill_rect(sx, sy + 1, 3, 2, fg); gfx_fill_rect(sx + 4, sy + 1, 3, 2, fg);
            gfx_fill_rect(sx, sy + 2, 7, 2, fg); gfx_fill_rect(sx + 1, sy + 4, 5, 2, fg);
            gfx_fill_rect(sx + 2, sy + 6, 3, 1, fg);
        } else if (C_SUIT(card) == 2) { /* Diamond */
            gfx_fill_rect(sx + 3, sy, 1, 7, fg);
            gfx_fill_rect(sx + 2, sy + 1, 3, 5, fg);
            gfx_fill_rect(sx + 1, sy + 2, 5, 3, fg);
        } else if (C_SUIT(card) == 0) { /* Spade */
            gfx_fill_rect(sx + 3, sy, 1, 6, fg);
            gfx_fill_rect(sx + 2, sy + 1, 3, 4, fg);
            gfx_fill_rect(sx + 1, sy + 2, 5, 3, fg);
            gfx_fill_rect(sx + 2, sy + 6, 3, 1, fg);
        } else { /* Club */
            gfx_fill_rect(sx + 2, sy, 3, 3, fg);
            gfx_fill_rect(sx, sy + 2, 7, 3, fg);
            gfx_fill_rect(sx + 3, sy + 4, 1, 3, fg);
            gfx_fill_rect(sx + 2, sy + 6, 3, 1, fg);
        }
    }
}

static void kl_render(int lang, uint16_t accent)
{
    gfx_fill_vgrad(0, 39, LCD_W, LCD_H - 39, rgb565(14, 58, 40), rgb565(8, 34, 24));
    draw_game_hdr("Klondike", kl_score, kl_moves, LT(lang, "HAMLE", "MOVES"), accent);

    const int cw = 30, ch = 40;
    /* Top row: Stock (0), Waste (1), spacer, Foundations 0..3 (9..12) */
    kl_draw_card(6,  46, cw, ch, kl_stock_n > 0 ? 0x01u : 0, 0, kl_cur == 0, accent);
    kl_draw_card(40, 46, cw, ch, kl_waste_n > 0 ? kl_waste[kl_waste_n - 1] : 0,
                 kl_sel_slot == 1, kl_cur == 1, accent);
    for (int f = 0; f < 4; f++) {
        uint8_t top = (kl_found_n[f] > 0) ? kl_found[f][kl_found_n[f] - 1] : 0;
        kl_draw_card(106 + f * 33, 46, cw, ch, top, 0, kl_cur == (9 + f), accent);
    }

    /* 7 Tableau columns (slots 2..8) */
    for (int col = 0; col < 7; col++) {
        int x = 6 + col * 33;
        int n = kl_tab_n[col];
        if (n == 0) {
            kl_draw_card(x, 96, cw, ch, 0, 0, kl_cur == (2 + col), accent);
            continue;
        }
        int step = (n > 10) ? 13 : 16;
        for (int r = 0; r < n; r++) {
            int y = 96 + r * step;
            int is_sel = (kl_sel_slot == (2 + col) && r >= kl_sel_idx);
            int is_cur = (kl_cur == (2 + col) && r == n - 1);
            int draw_h = (r == n - 1) ? ch : (step + 8);
            kl_draw_card(x, y, cw, draw_h, kl_tab[col][r], is_sel, is_cur, accent);
        }
    }

    gfx_fill_rect(0, LCD_H - 18, LCD_W, 18, rgb565(8, 22, 16));
    gfx_draw_text_centered(&font_micro, LCD_W / 2, LCD_H - 13,
        LT(lang, "Tekerlek: Seç • Sel: Taşı • Play: Kart Çek", "Wheel: Move • Sel: Pick/Place • Play: Draw"),
        rgb565(168, 210, 186), 235);
}

/* ============================================================================
 *  3. MAZE — Original iPod Nano 4G/5G Accelerometer Tilt Marble Labyrinth!
 * ============================================================================ */
#define MZ_W 12
#define MZ_H 15

/* Tiles: '#'=wall, '.'=floor, 'S'=start, 'G'=goal, 'O'=hole, 'K'=key, 'D'=door, 'B'=bumper */
static const char *MZ_MAPS[5][MZ_H] = {
    {
        "############",
        "#S...#.....#",
        "###..#.##..#",
        "#....#..#..#",
        "#.####..#O.#",
        "#.#.....#..#",
        "#.#.###.##.#",
        "#...#...#..#",
        "#####.#.#.##",
        "#.....#....#",
        "#.#######.##",
        "#.#.....#..#",
        "#...###...G#",
        "#O..#....###",
        "############"
    },
    {
        "############",
        "#S..O#....K#",
        "#.##.#.###.#",
        "#.#..#...#.#",
        "#.#.####.#.#",
        "#....O...#.#",
        "######.###.#",
        "#......#...#",
        "#.######.#.#",
        "#.#..O...#.#",
        "#.#.######.#",
        "#...#....D.#",
        "###.#.##.#.#",
        "#.....#..#G#",
        "############"
    },
    {
        "############",
        "#S...#..O..#",
        "####.#.###.#",
        "#..B.#.#K#.#",
        "#.##.#.#.#.#",
        "#.#..#...#.#",
        "#.#.######.#",
        "#.#....O...#",
        "#.####.###.#",
        "#....#...#.#",
        "####.###.#.#",
        "#O...#...D.#",
        "#.####.###.#",
        "#......#..G#",
        "############"
    },
    {
        "############",
        "#S.#...O..K#",
        "#..#.#####.#",
        "##.#.....#.#",
        "#..#####.#.#",
        "#.O....#.#.#",
        "#.####.#.#.#",
        "#.#..B.#...#",
        "#.#.######.#",
        "#...#....#.#",
        "#####.##.#.#",
        "#.....#O.D.#",
        "#.#####.##.#",
        "#.......#G.#",
        "############"
    },
    {
        "############",
        "#S..#..O..K#",
        "###.#.####.#",
        "#...#....#.#",
        "#.######.#.#",
        "#.#O...#.#.#",
        "#.#.##.#.#.#",
        "#...#B...#.#",
        "###.####.#.#",
        "#...#..O.#.#",
        "#.###.##.#.#",
        "#.#...#..D.#",
        "#.#.###.##.#",
        "#.....#...G#",
        "############"
    }
};

static int      mz_level = 0;
static int      mz_bx = 0, mz_by = 0; /* Q8 pixel coords inside 216x270 board */
static int      mz_vx = 0, mz_vy = 0;
static int      mz_has_key = 0;
static int      mz_lives = 3;
static uint32_t mz_score = 0;
static int      mz_cal_ax = 44, mz_cal_ay = 0; /* Neutral tilt calibration */
static uint32_t mz_lvl_start_ms = 0;

static void mz_load_level(int lvl, uint32_t now_ms)
{
    mz_level = lvl % 5;
    mz_has_key = 0;
    mz_vx = 0; mz_vy = 0;
    mz_lvl_start_ms = now_ms;
    for (int r = 0; r < MZ_H; r++) {
        for (int c = 0; c < MZ_W; c++) {
            if (MZ_MAPS[mz_level][r][c] == 'S') {
                mz_bx = (c * 18 + 9) << 8;
                mz_by = (r * 18 + 9) << 8;
            }
        }
    }
    int ax = 44, ay = 0, az = 0;
    if (hal_accel_read(&ax, &ay, &az) == 0) {
        mz_cal_ax = ax;
        mz_cal_ay = ay;
    }
}

static void mz_init(uint32_t now_ms)
{
    mz_lives = 3;
    mz_score = 0;
    mz_load_level(0, now_ms);
}

static int mz_is_solid(int c, int r)
{
    if (c < 0 || c >= MZ_W || r < 0 || r >= MZ_H) return 1;
    char ch = MZ_MAPS[mz_level][r][c];
    if (ch == '#') return 1;
    if (ch == 'D' && !mz_has_key) return 1;
    return 0;
}

static void mz_tick(const InputState *in, uint32_t now_ms)
{
    /* Real hardware LIS331DLM accelerometer tilt physics! */
    int ax = mz_cal_ax, ay = mz_cal_ay, az = 0;
    if (hal_accel_read(&ax, &ay, &az) == 0) {
        if (in->pressed & BTN_SELECT) {
            /* Recalibrate neutral tilt angle on Center button press! */
            mz_cal_ax = ax;
            mz_cal_ay = ay;
        }
        int tx = -(ay - mz_cal_ay); /* side-to-side tilt */
        int ty =  (ax - mz_cal_ax); /* forward/back tilt */
        if (tx > -4 && tx < 4) tx = 0;
        if (ty > -4 && ty < 4) ty = 0;
        mz_vx += tx * 7;
        mz_vy += ty * 7;
    }
    /* Click Wheel & button fallback control (works even flat on desk or in sim!) */
    if (in->scroll != 0)      mz_vx += in->scroll * 140;
    if (in->held & BTN_RIGHT) mz_vx += 85;
    if (in->held & BTN_LEFT)  mz_vx -= 85;
    if (in->held & BTN_PLAY)  mz_vy += 85;
    if (in->held & BTN_SELECT) mz_vy -= 85;

    /* Smooth rolling friction & terminal speed clamp */
    mz_vx = (mz_vx * 228) >> 8;
    mz_vy = (mz_vy * 228) >> 8;
    if (mz_vx > 540) mz_vx = 540; else if (mz_vx < -540) mz_vx = -540;
    if (mz_vy > 540) mz_vy = 540; else if (mz_vy < -540) mz_vy = -540;

    const int rad = 6 << 8;
    int nx = mz_bx + mz_vx;
    int c_l = (nx - rad) / (18 << 8), c_r = (nx + rad) / (18 << 8);
    int r_t = (mz_by - rad) / (18 << 8), r_b = (mz_by + rad) / (18 << 8);
    if (mz_is_solid(c_l, r_t) || mz_is_solid(c_l, r_b) || mz_is_solid(c_r, r_t) || mz_is_solid(c_r, r_b)) {
        mz_vx = -(mz_vx / 3);
    } else {
        mz_bx = nx;
    }

    int ny = mz_by + mz_vy;
    c_l = (mz_bx - rad) / (18 << 8); c_r = (mz_bx + rad) / (18 << 8);
    r_t = (ny - rad) / (18 << 8);    r_b = (ny + rad) / (18 << 8);
    if (mz_is_solid(c_l, r_t) || mz_is_solid(c_l, r_b) || mz_is_solid(c_r, r_t) || mz_is_solid(c_r, r_b)) {
        mz_vy = -(mz_vy / 3);
    } else {
        mz_by = ny;
    }

    int mc = (mz_bx >> 8) / 18;
    int mr = (mz_by >> 8) / 18;
    if (mc >= 0 && mc < MZ_W && mr >= 0 && mr < MZ_H) {
        char tile = MZ_MAPS[mz_level][mr][mc];
        if (tile == 'K' && !mz_has_key) {
            mz_has_key = 1;
            mz_score += 150;
        } else if (tile == 'B') {
            mz_vx = -mz_vx * 2;
            mz_vy = -mz_vy * 2;
        } else if (tile == 'O') {
            /* Distance to hole center */
            int dx = (mz_bx >> 8) - (mc * 18 + 9);
            int dy = (mz_by >> 8) - (mr * 18 + 9);
            if (dx * dx + dy * dy < 42) {
                mz_lives--;
                if (mz_lives <= 0) g_ig_over = 1;
                else mz_load_level(mz_level, now_ms);
            }
        } else if (tile == 'G') {
            uint32_t sec = (now_ms - mz_lvl_start_ms) / 1000u;
            uint32_t bonus = (sec < 45u) ? ((45u - sec) * 10u) : 50u;
            mz_score += 300u + bonus;
            if (mz_level >= 4) g_ig_won = 1;
            else mz_load_level(mz_level + 1, now_ms);
        }
    }
}

static void mz_render(int lang, uint16_t accent, uint32_t now_ms)
{
    gfx_fill_vgrad(0, 39, LCD_W, LCD_H - 39, rgb565(18, 22, 30), rgb565(10, 12, 18));
    draw_game_hdr("Maze", mz_score, mz_level + 1, LT(lang, "SEVİYE", "LEVEL"), accent);

    const int ox = 12, oy = 48; /* 12*18 = 216 px wide, 15*18 = 270 px tall -> fits y=48..318! */
    gfx_fill_rect(ox - 2, oy - 2, MZ_W * 18 + 4, MZ_H * 18 + 4, rgb565(64, 72, 86));
    for (int r = 0; r < MZ_H; r++) {
        for (int c = 0; c < MZ_W; c++) {
            int x = ox + c * 18, y = oy + r * 18;
            char ch = MZ_MAPS[mz_level][r][c];
            if (ch == '#') {
                gfx_fill_rect(x, y, 18, 18, rgb565(56, 64, 78));
                gfx_fill_rect(x, y, 18, 2, rgb565(96, 108, 128));
                gfx_fill_rect(x, y + 16, 18, 2, rgb565(26, 30, 38));
            } else {
                gfx_fill_rect(x, y, 18, 18, ((r + c) & 1) ? rgb565(22, 26, 34) : rgb565(19, 23, 30));
                if (ch == 'O') {
                    gfx_fill_circle_aa(x + 9, y + 9, 7, rgb565(4, 5, 8), 255);
                    gfx_stroke_circle_aa(x + 9, y + 9, 7, 1, rgb565(76, 84, 98), 180);
                } else if (ch == 'G') {
                    int pulse = (int)((now_ms / 180u) & 3u);
                    gfx_fill_circle_aa(x + 9, y + 9, 7, rgb565(36, 198, 128), 220);
                    gfx_fill_circle_aa(x + 9, y + 9, 3 + (pulse & 1), rgb565(180, 255, 220), 255);
                } else if (ch == 'K' && !mz_has_key) {
                    gfx_fill_circle_aa(x + 9, y + 9, 5, rgb565(252, 206, 48), 255);
                    gfx_fill_circle_aa(x + 8, y + 8, 2, 0xFFFF, 200);
                } else if (ch == 'D' && !mz_has_key) {
                    gfx_fill_rect(x + 1, y + 1, 16, 16, rgb565(192, 42, 48));
                    gfx_fill_rect(x + 5, y + 7, 8, 4, rgb565(252, 206, 48));
                } else if (ch == 'B') {
                    gfx_fill_circle_aa(x + 9, y + 9, 6, accent, 255);
                    gfx_stroke_circle_aa(x + 9, y + 9, 6, 1, 0xFFFF, 180);
                }
            }
        }
    }

    /* Chrome 3D Steel Marble with specular reflection */
    int mx = ox + (mz_bx >> 8);
    int my = oy + (mz_by >> 8);
    gfx_fill_circle_aa(mx + 2, my + 2, 6, 0x0000, 140);
    gfx_fill_circle_aa(mx, my, 6, rgb565(176, 192, 212), 255);
    gfx_fill_circle_aa(mx - 2, my - 2, 2, 0xFFFF, 255);

    /* Bottom status: Lives + Tilt calibrate hint */
    for (int i = 0; i < mz_lives; i++)
        gfx_fill_circle_aa(18 + i * 16, LCD_H - 34, 5, rgb565(250, 72, 76), 255);
    if (mz_has_key)
        gfx_draw_text_right(&font_ui_sm_bold, LCD_W - 12, LCD_H - 40, LT(lang, "ANAHTAR OK", "KEY OK"), rgb565(252, 206, 48), 255);
    gfx_draw_text_centered(&font_micro, LCD_W / 2, LCD_H - 15,
        LT(lang, "Cihazı Eğ: Yuvarla • Sel: Kalibre Et", "Tilt iPod: Roll • Sel: Recalibrate"),
        rgb565(146, 158, 178), 235);
}

/* ============================================================================
 *  4. MUSIC QUIZ — Original Apple iPod Music Quiz (Plays Your Real MP3s!)
 * ============================================================================ */
static const TrackInfo  *mq_tracks = NULL;
static int               mq_track_count = 0;
static IpodQuizPlayTrackFn mq_play_cb = NULL;
static int               mq_round = 0;
static int               mq_correct_slot = 0;
static int               mq_sel = 0;
static int               mq_answered = 0; /* 0=playing, 1=correct, -1=wrong/timeout */
static uint32_t          mq_round_start_ms = 0;
static uint32_t          mq_reveal_until = 0;
static uint32_t          mq_score = 0;
static int               mq_streak = 0;
static char              mq_choices[5][48];
static char              mq_artist[40];

static const char *MQ_FALLBACK[8] = {
    "Virtual Insanity", "Instant Crush", "After Dark", "Smooth Criminal",
    "Enjoy the Silence", "Bohemian Rhapsody", "Billie Jean", "Starboy"
};

static void mq_start_round(uint32_t now_ms)
{
    mq_sel = 0;
    mq_answered = 0;
    mq_round_start_ms = now_ms;
    mq_correct_slot = (int)(irng() % 5u);

    if (mq_tracks && mq_track_count > 0) {
        int ans = (int)(irng() % (uint32_t)mq_track_count);
        icopy(mq_choices[mq_correct_slot], 48, mq_tracks[ans].title);
        icopy(mq_artist, 40, mq_tracks[ans].artist);
        if (mq_play_cb) mq_play_cb(ans);

        int used[5] = { ans, -1, -1, -1, -1 };
        int un = 1;
        for (int i = 0; i < 5; i++) {
            if (i == mq_correct_slot) continue;
            int pick = -1;
            for (int tries = 0; tries < 24 && mq_track_count > un; tries++) {
                int cand = (int)(irng() % (uint32_t)mq_track_count);
                int dup = 0;
                for (int k = 0; k < un; k++) if (used[k] == cand) dup = 1;
                if (!dup) { pick = cand; break; }
            }
            if (pick >= 0) {
                used[un++] = pick;
                icopy(mq_choices[i], 48, mq_tracks[pick].title);
            } else {
                icopy(mq_choices[i], 48, MQ_FALLBACK[(i + mq_round) & 7]);
            }
        }
    } else {
        strcpy(mq_artist, "iPod Classic Library");
        for (int i = 0; i < 5; i++)
            icopy(mq_choices[i], 48, MQ_FALLBACK[(mq_round + i) & 7]);
    }
}

static void mq_init(uint32_t now_ms)
{
    mq_round = 1;
    mq_score = 0;
    mq_streak = 0;
    mq_start_round(now_ms);
}

static void mq_tick(const InputState *in, uint32_t now_ms)
{
    if (mq_answered != 0) {
        if (now_ms >= mq_reveal_until || (in->pressed & BTN_SELECT)) {
            if (mq_round >= 10) {
                g_ig_won = 1;
            } else {
                mq_round++;
                mq_start_round(now_ms);
            }
        }
        return;
    }

    if (in->scroll != 0) {
        mq_sel += in->scroll;
        if (mq_sel < 0) mq_sel = 0;
        if (mq_sel > 4) mq_sel = 4;
    }
    if (in->pressed & BTN_RIGHT) { if (mq_sel < 4) mq_sel++; }
    if (in->pressed & BTN_LEFT)  { if (mq_sel > 0) mq_sel--; }

    uint32_t elapsed = now_ms - mq_round_start_ms;
    if (elapsed >= 12000u) {
        mq_answered = -1;
        mq_streak = 0;
        mq_reveal_until = now_ms + 2200u;
        return;
    }

    if (in->pressed & BTN_SELECT) {
        if (mq_sel == mq_correct_slot) {
            mq_answered = 1;
            mq_streak++;
            uint32_t bonus = (12000u - elapsed) / 60u;
            mq_score += 100u + bonus + (uint32_t)(mq_streak * 20);
        } else {
            mq_answered = -1;
            mq_streak = 0;
        }
        mq_reveal_until = now_ms + 2000u;
    }
}

static void mq_render(int lang, uint16_t accent, uint32_t now_ms)
{
    gfx_fill_vgrad(0, 39, LCD_W, LCD_H - 39, rgb565(16, 20, 28), rgb565(8, 10, 14));
    char rtag[20], rn[8];
    strcpy(rtag, LT(lang, "TUR ", "ROUND "));
    iu32(rn, (uint32_t)mq_round); iscat(rtag, sizeof(rtag), rn);
    iscat(rtag, sizeof(rtag), "/10");
    draw_game_hdr(LT(lang, "Müzik Testi", "Music Quiz"), mq_score, -1, rtag, accent);

    /* Countdown bar (12s) */
    uint32_t el = mq_answered ? 12000u : (now_ms - mq_round_start_ms);
    if (el > 12000u) el = 12000u;
    int pm = (int)(((12000u - el) * 1000u) / 12000u);
    gfx_classic_scrubber(14, 52, LCD_W - 28, 12, pm);

    gfx_draw_text_centered(&font_ui_sm_bold, LCD_W / 2, 74,
        mq_answered == 1  ? LT(lang, "DOĞRU CEVAP!", "CORRECT!")
      : mq_answered == -1 ? LT(lang, "YANLIŞ / SÜRE DOLDU", "WRONG / TIME UP")
                          : LT(lang, "Bu şarkının adı nedir?", "Name that tune!"),
        mq_answered == 1 ? rgb565(88, 240, 128) : (mq_answered == -1 ? rgb565(250, 76, 76) : 0xFFFF), 255);

    for (int i = 0; i < 5; i++) {
        int y = 104 + i * 44;
        uint16_t bg = rgb565(24, 28, 38);
        uint16_t fg = rgb565(228, 234, 244);
        if (mq_answered != 0 && i == mq_correct_slot) {
            bg = rgb565(24, 118, 62);
            fg = 0xFFFF;
        } else if (mq_answered == -1 && i == mq_sel) {
            bg = rgb565(146, 32, 38);
            fg = 0xFFFF;
        }
        if (mq_answered == 0 && i == mq_sel) {
            gfx_classic_selbar(10, y, LCD_W - 20, 36);
            fg = 0xFFFF;
        } else {
            gfx_fill_round_rect(10, y, LCD_W - 20, 36, 7, bg, 255);
            gfx_stroke_round_rect(10, y, LCD_W - 20, 36, 7, rgb565(56, 64, 80), 200);
        }
        gfx_draw_text_clipped(&font_ui_sm_bold, 20, y + 11, LCD_W - 40, mq_choices[i], fg, 255);
    }

    if (mq_answered != 0) {
        gfx_draw_text_centered(&font_micro, LCD_W / 2, 336, mq_artist, rgb565(178, 192, 214), 245);
    } else {
        char st[28], nb[10];
        strcpy(st, LT(lang, "Seri: ", "Streak: "));
        iu32(nb, (uint32_t)mq_streak); iscat(st, sizeof(st), nb);
        gfx_draw_text_centered(&font_micro, LCD_W / 2, 336, st, accent, 240);
    }
    gfx_draw_text_centered(&font_micro, LCD_W / 2, LCD_H - 16,
        LT(lang, "Tekerlek: Seç • Select: Onayla", "Wheel: Pick • Select: Confirm"),
        rgb565(138, 150, 170), 230);
}

/* ============================================================================
 *  PUBLIC API & .IPG PACKAGE INSPECTOR
 * ============================================================================ */
void ipod_games_launch(int game_id, uint32_t now_ms,
                       const TrackInfo *tracks, int track_count,
                       IpodQuizPlayTrackFn play_cb)
{
    g_ig_id      = game_id;
    g_ig_paused  = 0;
    g_ig_over    = 0;
    g_ig_won     = 0;
    g_ig_last_ms = now_ms;
    g_ig_rng     ^= (now_ms * 2654435761u) ^ 0x9E3779B9u;
    mq_tracks      = tracks;
    mq_track_count = track_count;
    mq_play_cb     = play_cb;

    switch (game_id) {
    case IPOD_GAME_VORTEX:   vx_init(); break;
    case IPOD_GAME_KLONDIKE: kl_init(); break;
    case IPOD_GAME_MAZE:     mz_init(now_ms); break;
    case IPOD_GAME_MQUIZ:    mq_init(now_ms); break;
    default: break;
    }
}

int ipod_games_active_id(void) { return g_ig_id; }

int ipod_games_needs_fast_loop(void)
{
    return (!g_ig_paused && !g_ig_over && !g_ig_won &&
            (g_ig_id == IPOD_GAME_VORTEX || g_ig_id == IPOD_GAME_MAZE || g_ig_id == IPOD_GAME_MQUIZ));
}

int ipod_games_tick(const InputState *in, uint32_t now_ms, int lang, int landscape)
{
    (void)lang; (void)landscape;
    if (g_ig_paused || g_ig_over || g_ig_won) {
        if (in->pressed & BTN_MENU) return 1;
        if (in->pressed & BTN_SELECT) {
            if (g_ig_over || g_ig_won)
                ipod_games_launch(g_ig_id, now_ms, mq_tracks, mq_track_count, mq_play_cb);
            else
                g_ig_paused = 0;
        }
        return 0;
    }

    if (in->pressed & BTN_MENU) {
        g_ig_paused = 1;
        return 0;
    }

    if (g_ig_id == IPOD_GAME_KLONDIKE) {
        kl_tick(in);
        return 0;
    }

    /* Fixed 30 FPS physics step for Vortex / Maze / Music Quiz */
    if ((now_ms - g_ig_last_ms) < 32u && in->pressed == 0 && in->scroll == 0)
        return 0;
    g_ig_last_ms = now_ms;

    switch (g_ig_id) {
    case IPOD_GAME_VORTEX: vx_tick(in); break;
    case IPOD_GAME_MAZE:   mz_tick(in, now_ms); break;
    case IPOD_GAME_MQUIZ:  mq_tick(in, now_ms); break;
    default: break;
    }
    return 0;
}

void ipod_games_render(uint16_t accent, int lang, uint32_t now_ms, int landscape, uint16_t *scratch_fb)
{
    uint32_t cur_score = (g_ig_id == IPOD_GAME_VORTEX)   ? vx_score
                       : (g_ig_id == IPOD_GAME_KLONDIKE) ? kl_score
                       : (g_ig_id == IPOD_GAME_MAZE)     ? mz_score
                       : mq_score;

    /* Portrait render (also supports clean widescreen rotate via scratch_fb for Vortex!) */
    if (landscape && g_ig_id == IPOD_GAME_VORTEX && scratch_fb) {
        /* Native 376x240 Widescreen Arcade Vortex: left neon tunnel + right HUD! */
        gfx_land_rect(0, 0, 376, 240, rgb565(6, 9, 16));
        /* Render Vortex centered cleanly in portrait scratch, then transfer to left 232x232 */
        gfx_fill_rect(0, 0, LCD_W, LCD_H, rgb565(6, 9, 16));
        vx_render_core(120, 120, 108, lang, accent, 1);
        memcpy(scratch_fb, g_fb, (size_t)(240 * 240) * sizeof(uint16_t));
        gfx_land_rect(0, 0, 376, 240, rgb565(6, 9, 16));
        for (int ly = 0; ly < 240; ly++)
            for (int lx = 0; lx < 240; lx++)
                gfx_land_px(lx, ly, scratch_fb[ly * LCD_W + lx]);
        /* Right Widescreen HUD Panel */
        gfx_land_rect(244, 0, 1, 240, rgb565(46, 54, 70));
        gfx_land_text(&font_title, 256, 16, "VORTEX", 0xFFFF);
        char sb[24], nb[12];
        strcpy(sb, LT(lang, "SKOR ", "SCORE ")); iu32(nb, vx_score); iscat(sb, sizeof(sb), nb);
        gfx_land_text(&font_ui_md_bold, 256, 52, sb, accent);
        strcpy(sb, LT(lang, "SEVİYE ", "LEVEL ")); iu32(nb, (uint32_t)vx_level); iscat(sb, sizeof(sb), nb);
        gfx_land_text(&font_ui_sm_bold, 256, 82, sb, rgb565(200, 212, 232));
        strcpy(sb, LT(lang, "CAN: ", "LIVES: ")); iu32(nb, (uint32_t)vx_lives); iscat(sb, sizeof(sb), nb);
        gfx_land_text(&font_ui_sm_bold, 256, 108, sb, rgb565(250, 76, 80));
        gfx_land_text(&font_micro, 256, 180, LT(lang, "Tekerlek: 360°", "Wheel: 360°"), rgb565(150, 162, 182));
        gfx_land_text(&font_micro, 256, 198, LT(lang, "Select: Fırlat", "Select: Launch"), rgb565(150, 162, 182));
        gfx_land_text(&font_micro, 256, 216, LT(lang, "Menu: Duraklat", "Menu: Pause"), rgb565(150, 162, 182));
        return;
    }

    switch (g_ig_id) {
    case IPOD_GAME_VORTEX:
        gfx_fill_vgrad(0, 39, LCD_W, LCD_H - 39, rgb565(6, 10, 20), rgb565(3, 5, 10));
        draw_game_hdr("Vortex 360°", vx_score, vx_combo, LT(lang, "KOMBO x", "COMBO x"), accent);
        vx_render_core(LCD_W / 2, 188, 108, lang, accent, 0);
        break;
    case IPOD_GAME_KLONDIKE:
        kl_render(lang, accent);
        break;
    case IPOD_GAME_MAZE:
        mz_render(lang, accent, now_ms);
        break;
    case IPOD_GAME_MQUIZ:
        mq_render(lang, accent, now_ms);
        break;
    default:
        break;
    }

    if (g_ig_paused || g_ig_over || g_ig_won)
        draw_pause_overlay(lang, accent, cur_score);
}

void ipod_games_render_ipg_info(const IpodGameEntry *e, uint16_t accent, int lang)
{
    if (!e) return;
    gfx_fill_vgrad(0, 24, LCD_W, LCD_H - 24, rgb565(20, 24, 34), rgb565(10, 12, 18));

    gfx_fill_round_rect(12, 36, LCD_W - 24, 152, 10, rgb565(16, 20, 28), 255);
    gfx_stroke_round_rect(12, 36, LCD_W - 24, 152, 10, accent, 220);

    gfx_draw_text_clipped(&font_title, 22, 46, LCD_W - 44, e->name, 0xFFFF, 255);
    gfx_draw_text(&font_micro, 22, 70,
        e->is_dir ? "iPod_Control/Games_RO Paketi" : "Apple iPod .ipg Arşivi (ZIP)",
        accent, 255);
    gfx_hairline(20, 86, LCD_W - 40);

    char b[48], nb[12];
    strcpy(b, "ID: "); iscat(b, sizeof(b), e->game_id[0] ? e->game_id : "-");
    gfx_draw_text_clipped(&font_micro, 22, 94, LCD_W - 44, b, rgb565(204, 212, 226), 245);

    strcpy(b, "Exec: "); iscat(b, sizeof(b), e->exec_name[0] ? e->exec_name : "Executable/*.bin");
    gfx_draw_text_clipped(&font_micro, 22, 112, LCD_W - 44, b, rgb565(204, 212, 226), 245);

    strcpy(b, LT(lang, "Boyut: ", "Size: "));
    iu32(nb, e->size / 1024u); iscat(b, sizeof(b), nb); iscat(b, sizeof(b), " KB");
    gfx_draw_text(&font_micro, 22, 130, b, rgb565(176, 188, 208), 240);

    const char *st = e->has_drm  ? LT(lang, "Durum: FairPlay DRM Şifreli", "Status: FairPlay DRM Encrypted")
                   : e->has_eapp ? LT(lang, "Durum: EAPP ARM İkili (RetailOS)", "Status: EAPP ARM Binary (RetailOS)")
                                 : LT(lang, "Durum: Apple RetailOS Paketi", "Status: Apple RetailOS Bundle");
    gfx_draw_text_clipped(&font_micro, 22, 150, LCD_W - 44, st,
        e->has_drm ? rgb565(250, 176, 62) : rgb565(92, 236, 128), 255);

    /* Honest hardware compatibility explanation */
    gfx_draw_text_centered(&font_ui_sm_bold, LCD_W / 2, 206,
        LT(lang, "Apple RetailOS / FairPlay Oyunu", "Apple RetailOS / FairPlay Game"), 0xFFFF, 255);
    gfx_draw_text_centered(&font_micro, LCD_W / 2, 228,
        LT(lang, "Bu 3. parti .ipg oyunu Apple'ın kapalı", "This 3rd-party .ipg binary requires"),
        rgb565(178, 190, 210), 235);
    gfx_draw_text_centered(&font_micro, LCD_W / 2, 244,
        LT(lang, "FairPlay DRM + OpenGL ES API'sini kullanır.", "Apple FairPlay DRM + RetailOS APIs."),
        rgb565(178, 190, 210), 235);
    gfx_draw_text_centered(&font_micro, LCD_W / 2, 266,
        LT(lang, "Dahili Vortex, Klondike, Maze ve Music Quiz", "Built-in Vortex, Klondike, Maze & Quiz"),
        rgb565(98, 236, 140), 245);
    gfx_draw_text_centered(&font_micro, LCD_W / 2, 282,
        LT(lang, "buradan doğrudan oynanabilir. DRM'li .ipg", "play natively here. For DRM .ipg titles,"),
        rgb565(98, 236, 140), 245);
    gfx_draw_text_centered(&font_micro, LCD_W / 2, 298,
        LT(lang, "için PC kurucudan Apple OS'a dönülebilir.", "switch to Stock OS via the PC installer."),
        rgb565(156, 170, 192), 235);

    gfx_draw_text_centered(&font_micro, LCD_W / 2, LCD_H - 22,
        LT(lang, "Menu: Geri Dön", "Menu: Back"), rgb565(140, 152, 172), 230);
}
