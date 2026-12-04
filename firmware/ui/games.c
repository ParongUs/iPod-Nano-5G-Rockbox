#include "games.h"
#include "gfx.h"
#include <string.h>

/* ============================================================================
 *  LIQUIDOS 27 ARCADE SUITE — 3 ADVANCED CLICK WHEEL GAMES
 *    1. Brickout Pro  (5-level Arkanoid: multi-ball, armor, bombs, power-ups)
 *    2. Tetrix Glass  (10x20 Liquid Glass Tetris: 7-bag, ghost, wall-kicks)
 *    3. Starwing      (30 FPS Space Shooter: waves, bosses, upgrades, EMP)
 * ============================================================================ */

static int      g_mode    = GAME_ID_HUB;
static int      g_hub_sel = 0;
static int      g_paused  = 0;
static int      g_gameover = 0;
static uint32_t g_last_step_ms = 0;
static uint32_t g_rng = 0x51A7F3C9u;

static uint32_t g_best_score[3] = { 0, 0, 0 };

static uint32_t grng(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}

static void g_u32(char *out, uint32_t v)
{
    char tmp[12]; int i = 0;
    if (v == 0) { out[0] = '0'; out[1] = 0; return; }
    while (v) { tmp[i++] = (char)('0' + (v % 10u)); v /= 10u; }
    int j = 0;
    while (i > 0) out[j++] = tmp[--i];
    out[j] = 0;
}

static inline const char *L(int lang, const char *tr, const char *en)
{
    return (lang == LANG_EN) ? en : tr;
}

/* Shared lightweight particle pool (28 glowing shards/sparks) */
#define MAX_PARTS 28
typedef struct {
    int16_t  x, y;     /* 8.4 fixed */
    int16_t  vx, vy;
    uint16_t col;
    uint8_t  life;
} Particle;
static Particle g_parts[MAX_PARTS];

static void parts_clear(void) { memset(g_parts, 0, sizeof(g_parts)); }

static void parts_burst(int px, int py, uint16_t col, int count)
{
    int spawned = 0;
    for (int i = 0; i < MAX_PARTS && spawned < count; i++) {
        if (g_parts[i].life == 0) {
            g_parts[i].x    = (int16_t)(px << 4);
            g_parts[i].y    = (int16_t)(py << 4);
            g_parts[i].vx   = (int16_t)(((int)(grng() % 65) - 32));
            g_parts[i].vy   = (int16_t)(((int)(grng() % 65) - 36));
            g_parts[i].col  = col;
            g_parts[i].life = (uint8_t)(10 + (grng() % 10));
            spawned++;
        }
    }
}

static void parts_step_and_draw(int draw_only)
{
    for (int i = 0; i < MAX_PARTS; i++) {
        if (!g_parts[i].life) continue;
        if (!draw_only) {
            g_parts[i].x = (int16_t)(g_parts[i].x + g_parts[i].vx);
            g_parts[i].y = (int16_t)(g_parts[i].y + g_parts[i].vy);
            g_parts[i].vy = (int16_t)(g_parts[i].vy + 2);
            g_parts[i].life--;
        }
        int sx = g_parts[i].x >> 4;
        int sy = g_parts[i].y >> 4;
        int a = (int)g_parts[i].life * 14;
        if (a > 240) a = 240;
        if (sx >= 2 && sx < LCD_W - 2 && sy >= 44 && sy < LCD_H - 2)
            gfx_fill_rect_alpha(sx, sy, 2, 2, g_parts[i].col, a);
    }
}

/* Specular Liquid Glass mini-block helper (used in Brickout, Tetrix & Hub art) */
static void draw_glass_block(int x, int y, int w, int h, int r, uint16_t col, int alpha)
{
    gfx_fill_round_rect(x, y, w, h, r, col, alpha);
    /* Crisp top specular glass highlight & subtle dark bottom bevel */
    if (w > 4 && h > 4) {
        gfx_fill_rect_alpha(x + 2, y + 1, w - 4, 2, 0xFFFF, (alpha * 115) >> 8);
        gfx_fill_rect_alpha(x + 2, y + h - 2, w - 4, 1, 0x0000, (alpha * 75) >> 8);
    }
}

/* Shared clean Apple pause / game over glass modal */
static void draw_game_overlay(const char *title, uint32_t score, uint32_t best,
                              int is_gameover, uint16_t accent, int lang)
{
    gfx_fill_rect_alpha(0, 0, LCD_W, LCD_H, rgb565(6, 8, 12), 135);
    gfx_glass_panel(26, 122, LCD_W - 52, 134, 13, 0, 152, 0, accent);
    gfx_draw_text_centered(&font_title, LCD_W / 2, 138, title, 0xFFFF, 255);

    char s1[24], s2[24], nb[12];
    strcpy(s1, L(lang, "Skor: ", "Score: "));
    g_u32(nb, score); strcat(s1, nb);
    strcpy(s2, L(lang, "En İyi: ", "Best: "));
    g_u32(nb, best); strcat(s2, nb);

    gfx_draw_text_centered(&font_body, LCD_W / 2, 168, s1, 0xFFFF, 240);
    gfx_draw_text_centered(&font_micro, LCD_W / 2, 188, s2, accent, 240);

    gfx_fill_round_rect(48, 212, LCD_W - 96, 28, 9, accent, 215);
    gfx_draw_text_centered(&font_body, LCD_W / 2, 219,
                           is_gameover ? L(lang, "Tekrar Oyna", "Play Again")
                                       : L(lang, "Devam Et", "Resume"),
                           0xFFFF, 255);
}

/* ============================================================================
 *  GAME 1: BRICKOUT PRO (5-LEVEL LIQUID GLASS ARKANOID)
 * ============================================================================ */
#define BK_COLS  8
#define BK_ROWS  6
#define BK_X0    9
#define BK_Y0    68
#define BK_BW    27
#define BK_BH    13
#define BK_GAP   1
#define BK_MAX_BALLS 3
#define BK_MAX_PUPS  4

typedef struct {
    int32_t x, y;   /* 8.8 fixed */
    int16_t vx, vy;
    uint8_t active;
    uint8_t stuck;
    int16_t tx[5], ty[5];
} BkBall;

typedef struct {
    int16_t x, y;
    uint8_t type;   /* 1=Wide, 2=Multi, 3=Fire, 4=Slow, 5=Life */
    uint8_t active;
} BkPup;

static struct {
    uint8_t  bricks[BK_ROWS][BK_COLS]; /* 0=empty, 1=norm, 2=armor2, 3=armor1, 4=bomb */
    uint8_t  bcol[BK_ROWS][BK_COLS];
    int      paddle_x;
    int      paddle_w;
    int      lives;
    int      level;
    int      combo;
    uint32_t score;
    uint16_t wide_ticks;
    uint16_t fire_ticks;
    uint16_t slow_ticks;
    BkBall   balls[BK_MAX_BALLS];
    BkPup    pups[BK_MAX_PUPS];
} g_bk;

static const uint16_t BK_PAL[6] = {
    0xF9CA, /* Coral Red */
    0xFD24, /* Apple Amber */
    0x3EC9, /* Mint Green */
    0x3D9F, /* Sky Blue */
    0x7B5F, /* Indigo */
    0xD2BC, /* Violet-Rose */
};

static void bk_spawn_ball_stuck(void)
{
    memset(g_bk.balls, 0, sizeof(g_bk.balls));
    g_bk.balls[0].active = 1;
    g_bk.balls[0].stuck  = 1;
    g_bk.balls[0].x = (g_bk.paddle_x + g_bk.paddle_w / 2) << 8;
    g_bk.balls[0].y = (342 - 6) << 8;
    g_bk.balls[0].vx = 360;
    g_bk.balls[0].vy = -640;
}

static void bk_load_level(int lv)
{
    g_bk.level = lv;
    memset(g_bk.bricks, 0, sizeof(g_bk.bricks));
    memset(g_bk.pups, 0, sizeof(g_bk.pups));
    int pat = (lv - 1) % 5;

    for (int r = 0; r < BK_ROWS; r++) {
        for (int c = 0; c < BK_COLS; c++) {
            uint8_t t = 0;
            if (pat == 0) {
                t = (r == 0) ? 2 : 1;
                if (r == 2 && (c == 3 || c == 4)) t = 4;
            } else if (pat == 1) {
                if (r == 0 || r == 5) t = (c % 2 == 0) ? 2 : 1;
                else if (c == 0 || c == 7) t = 2;
                else t = (r == 2 && (c == 2 || c == 5)) ? 4 : 1;
            } else if (pat == 2) {
                int dist = (c < 4 ? 3 - c : c - 4) + (r < 3 ? 2 - r : r - 3);
                if (dist <= 4) t = (dist == 0) ? 4 : (dist == 4 ? 2 : 1);
            } else if (pat == 3) {
                if (r == 1 || r == 4) t = 2;
                else if (c != 3 && c != 4) t = 1;
                if (r == 2 && (c == 1 || c == 6)) t = 4;
            } else {
                t = ((r + c) & 1) ? 2 : 1;
                if (r == 3 && (c == 2 || c == 5)) t = 4;
            }
            g_bk.bricks[r][c] = t;
            g_bk.bcol[r][c]   = (uint8_t)((r + c / 2 + lv) % 6);
        }
    }
    g_bk.paddle_w = 56;
    g_bk.paddle_x = (LCD_W - g_bk.paddle_w) / 2;
    g_bk.wide_ticks = 0;
    g_bk.fire_ticks = 0;
    g_bk.slow_ticks = 0;
    bk_spawn_ball_stuck();
}

static void bk_start(void)
{
    parts_clear();
    g_bk.score = 0;
    g_bk.lives = 3;
    g_bk.combo = 0;
    g_paused   = 0;
    g_gameover = 0;
    bk_load_level(1);
}

static void bk_maybe_drop_pup(int px, int py)
{
    if ((grng() % 100u) >= 24u) return;
    for (int i = 0; i < BK_MAX_PUPS; i++) {
        if (!g_bk.pups[i].active) {
            g_bk.pups[i].active = 1;
            g_bk.pups[i].x = (int16_t)px;
            g_bk.pups[i].y = (int16_t)py;
            uint32_t roll = grng() % 100u;
            if (roll < 28)      g_bk.pups[i].type = 1; /* Wide */
            else if (roll < 56) g_bk.pups[i].type = 2; /* Multi */
            else if (roll < 78) g_bk.pups[i].type = 3; /* Fire */
            else if (roll < 92) g_bk.pups[i].type = 4; /* Slow */
            else                g_bk.pups[i].type = 5; /* +Life */
            break;
        }
    }
}

static void bk_damage_brick(int r, int c, int force_break)
{
    if (r < 0 || r >= BK_ROWS || c < 0 || c >= BK_COLS) return;
    uint8_t b = g_bk.bricks[r][c];
    if (!b) return;
    int bx = BK_X0 + c * (BK_BW + BK_GAP) + BK_BW / 2;
    int by = BK_Y0 + r * (BK_BH + BK_GAP) + BK_BH / 2;

    if (b == 2 && !force_break) {
        g_bk.bricks[r][c] = 3;
        g_bk.score += 15;
        parts_burst(bx, by, rgb565(220, 228, 240), 4);
        return;
    }

    int is_bomb = (b == 4);
    g_bk.bricks[r][c] = 0;
    g_bk.combo++;
    int mult = g_bk.combo > 5 ? 5 : g_bk.combo;
    g_bk.score += (uint32_t)((is_bomb ? 60 : 25) * mult);
    if (g_bk.score > g_best_score[0]) g_best_score[0] = g_bk.score;
    parts_burst(bx, by, is_bomb ? rgb565(255, 200, 60) : BK_PAL[g_bk.bcol[r][c]], is_bomb ? 10 : 5);
    bk_maybe_drop_pup(bx, by);

    if (is_bomb) {
        for (int dr = -1; dr <= 1; dr++)
            for (int dc = -1; dc <= 1; dc++)
                if (dr || dc) bk_damage_brick(r + dr, c + dc, 1);
    }
}

static void bk_step(void)
{
    if (g_bk.wide_ticks) {
        g_bk.wide_ticks--;
        if (g_bk.wide_ticks == 0) {
            g_bk.paddle_x += 12;
            g_bk.paddle_w = 56;
            if (g_bk.paddle_x + g_bk.paddle_w > LCD_W - 8) g_bk.paddle_x = LCD_W - 8 - g_bk.paddle_w;
        }
    }
    if (g_bk.fire_ticks) g_bk.fire_ticks--;
    if (g_bk.slow_ticks) g_bk.slow_ticks--;

    /* Step falling power-ups */
    for (int i = 0; i < BK_MAX_PUPS; i++) {
        if (!g_bk.pups[i].active) continue;
        g_bk.pups[i].y = (int16_t)(g_bk.pups[i].y + 3);
        if (g_bk.pups[i].y >= 336 && g_bk.pups[i].y <= 354 &&
            g_bk.pups[i].x >= g_bk.paddle_x - 6 && g_bk.pups[i].x <= g_bk.paddle_x + g_bk.paddle_w + 6) {
            uint8_t pt = g_bk.pups[i].type;
            g_bk.pups[i].active = 0;
            g_bk.score += 50;
            if (g_bk.score > g_best_score[0]) g_best_score[0] = g_bk.score;
            if (pt == 1) {
                if (g_bk.paddle_w < 80) { g_bk.paddle_x -= 12; g_bk.paddle_w = 80; }
                if (g_bk.paddle_x < 8) g_bk.paddle_x = 8;
                if (g_bk.paddle_x + g_bk.paddle_w > LCD_W - 8) g_bk.paddle_x = LCD_W - 8 - g_bk.paddle_w;
                g_bk.wide_ticks = 360;
            } else if (pt == 2) {
                /* Multi-ball: clone first active ball! */
                int src = -1;
                for (int b = 0; b < BK_MAX_BALLS; b++) if (g_bk.balls[b].active) { src = b; break; }
                if (src >= 0) {
                    for (int b = 0; b < BK_MAX_BALLS; b++) {
                        if (!g_bk.balls[b].active) {
                            g_bk.balls[b] = g_bk.balls[src];
                            g_bk.balls[b].stuck = 0;
                            g_bk.balls[b].vx = (int16_t)(g_bk.balls[src].vx + (b == 1 ? 260 : -260));
                            if (g_bk.balls[b].vy > 0) g_bk.balls[b].vy = (int16_t)-g_bk.balls[b].vy;
                        }
                    }
                }
            } else if (pt == 3) {
                g_bk.fire_ticks = 240;
            } else if (pt == 4) {
                g_bk.slow_ticks = 240;
            } else if (pt == 5 && g_bk.lives < 5) {
                g_bk.lives++;
            }
            parts_burst(g_bk.pups[i].x, 342, 0xFFFF, 6);
        } else if (g_bk.pups[i].y > LCD_H) {
            g_bk.pups[i].active = 0;
        }
    }

    int active_balls = 0;
    int speed_mul = g_bk.slow_ticks ? 175 : (256 + (g_bk.level - 1) * 18);
    if (speed_mul > 340) speed_mul = 340;

    for (int b = 0; b < BK_MAX_BALLS; b++) {
        BkBall *bl = &g_bk.balls[b];
        if (!bl->active) continue;
        active_balls++;

        if (bl->stuck) {
            bl->x = (g_bk.paddle_x + g_bk.paddle_w / 2) << 8;
            bl->y = (342 - 6) << 8;
            continue;
        }

        /* Save comet trail */
        for (int t = 4; t > 0; t--) { bl->tx[t] = bl->tx[t - 1]; bl->ty[t] = bl->ty[t - 1]; }
        bl->tx[0] = (int16_t)(bl->x >> 8);
        bl->ty[0] = (int16_t)(bl->y >> 8);

        int32_t nx = bl->x + ((bl->vx * speed_mul) >> 8);
        int32_t ny = bl->y + ((bl->vy * speed_mul) >> 8);
        int px = nx >> 8, py = ny >> 8;

        /* Walls */
        if (px < 12) { nx = 12 << 8; bl->vx = (int16_t)(bl->vx < 0 ? -bl->vx : bl->vx); }
        else if (px > LCD_W - 12) { nx = (LCD_W - 12) << 8; bl->vx = (int16_t)(bl->vx > 0 ? -bl->vx : bl->vx); }
        if (py < 56) { ny = 56 << 8; bl->vy = (int16_t)(bl->vy < 0 ? -bl->vy : bl->vy); }

        /* Paddle bounce */
        if (bl->vy > 0 && py >= 338 && py <= 350 &&
            px >= g_bk.paddle_x - 4 && px <= g_bk.paddle_x + g_bk.paddle_w + 4) {
            ny = 338 << 8;
            int rel = (px - (g_bk.paddle_x + g_bk.paddle_w / 2)) * 256 / (g_bk.paddle_w / 2);
            if (rel < -240) rel = -240;
            if (rel > 240)  rel = 240;
            bl->vx = (int16_t)((rel * 660) >> 8);
            bl->vy = (int16_t)-(680 - ((rel < 0 ? -rel : rel) >> 1));
            g_bk.combo = 0;
        }

        /* Brick collision */
        int c = (px - BK_X0) / (BK_BW + BK_GAP);
        int r = (py - BK_Y0) / (BK_BH + BK_GAP);
        if (c >= 0 && c < BK_COLS && r >= 0 && r < BK_ROWS && g_bk.bricks[r][c]) {
            int fire = (g_bk.fire_ticks > 0);
            bk_damage_brick(r, c, fire);
            if (!fire) {
                int prev_py = bl->y >> 8;
                int btop = BK_Y0 + r * (BK_BH + BK_GAP);
                int bbot = btop + BK_BH;
                if (prev_py < btop || prev_py > bbot) bl->vy = (int16_t)-bl->vy;
                else bl->vx = (int16_t)-bl->vx;
            }
        }

        bl->x = nx;
        bl->y = ny;

        if ((bl->y >> 8) > LCD_H + 4) {
            bl->active = 0;
            active_balls--;
        }
    }

    if (active_balls <= 0) {
        g_bk.lives--;
        g_bk.combo = 0;
        if (g_bk.lives <= 0) {
            g_gameover = 1;
        } else {
            bk_spawn_ball_stuck();
        }
    }

    /* Check level clear */
    int remain = 0;
    for (int r = 0; r < BK_ROWS; r++)
        for (int c = 0; c < BK_COLS; c++)
            if (g_bk.bricks[r][c]) remain++;
    if (remain == 0) {
        g_bk.score += 250;
        if (g_bk.score > g_best_score[0]) g_best_score[0] = g_bk.score;
        bk_load_level(g_bk.level + 1);
    }
}

static void bk_render(uint16_t accent, int lang)
{
    gfx_blit_wallpaper();
    /* Smoked dark arcade glass arena */
    gfx_glass_panel(6, 50, LCD_W - 12, LCD_H - 56, 12, 0, 178, 0, accent);

    /* Sleek top HUD glass bar */
    gfx_glass_panel(6, 10, LCD_W - 12, 34, 10, 0, 152, 0, accent);
    char lv[12], sc[16], nb[12];
    strcpy(lv, "LV "); g_u32(nb, (uint32_t)g_bk.level); strcat(lv, nb);
    gfx_draw_text(&font_micro, 16, 22, lv, accent, 250);
    g_u32(sc, g_bk.score);
    gfx_draw_text_centered(&font_title, LCD_W / 2, 18, sc, 0xFFFF, 255);
    /* Lives dots on right */
    for (int i = 0; i < g_bk.lives; i++)
        gfx_fill_circle_aa(LCD_W - 18 - i * 10, 27, 3, rgb565(255, 86, 108), 245);

    /* Bricks */
    for (int r = 0; r < BK_ROWS; r++) {
        for (int c = 0; c < BK_COLS; c++) {
            uint8_t t = g_bk.bricks[r][c];
            if (!t) continue;
            int bx = BK_X0 + c * (BK_BW + BK_GAP);
            int by = BK_Y0 + r * (BK_BH + BK_GAP);
            uint16_t col = BK_PAL[g_bk.bcol[r][c]];
            if (t == 2)      col = rgb565(175, 184, 200);
            else if (t == 3) col = rgb565(115, 124, 140);
            else if (t == 4) col = rgb565(255, 185, 42);
            draw_glass_block(bx, by, BK_BW, BK_BH, 4, col, (t == 3) ? 185 : 230);
            if (t == 4) gfx_fill_circle_aa(bx + BK_BW / 2, by + BK_BH / 2, 2, 0xFFFF, 240);
        }
    }

    /* Power-ups */
    static const char *PL[6] = { "", "W", "M", "F", "S", "+" };
    static const uint16_t PC[6] = { 0, 0x3E7F, 0xE29F, 0xFC84, 0x3EC9, 0xF9CA };
    for (int i = 0; i < BK_MAX_PUPS; i++) {
        if (!g_bk.pups[i].active) continue;
        int px = g_bk.pups[i].x, py = g_bk.pups[i].y;
        uint8_t pt = g_bk.pups[i].type;
        draw_glass_block(px - 10, py - 6, 20, 13, 6, PC[pt], 235);
        gfx_draw_text_centered(&font_micro, px, py - 4, PL[pt], 0xFFFF, 255);
    }

    /* Paddle (Apple brushed liquid glass bar) */
    uint16_t pcol = g_bk.fire_ticks ? rgb565(255, 148, 42) : (g_bk.wide_ticks ? rgb565(68, 195, 255) : rgb565(228, 234, 245));
    draw_glass_block(g_bk.paddle_x, 342, g_bk.paddle_w, 10, 5, pcol, 245);

    /* Balls + comet trails */
    uint16_t bcol = g_bk.fire_ticks ? rgb565(255, 168, 45) : 0xFFFF;
    for (int b = 0; b < BK_MAX_BALLS; b++) {
        if (!g_bk.balls[b].active) continue;
        if (!g_bk.balls[b].stuck) {
            for (int t = 4; t >= 0; t--) {
                if (g_bk.balls[b].tx[t] > 0)
                    gfx_fill_circle_aa(g_bk.balls[b].tx[t], g_bk.balls[b].ty[t], 3 - t / 2,
                                       g_bk.fire_ticks ? rgb565(255, 110, 30) : accent, 110 - t * 20);
            }
        }
        gfx_fill_circle_aa(g_bk.balls[b].x >> 8, g_bk.balls[b].y >> 8, 4, bcol, 255);
    }

    parts_step_and_draw(g_paused || g_gameover);

    if (g_bk.combo >= 3 && !g_paused && !g_gameover) {
        char cb[10] = "×"; char nb2[6]; g_u32(nb2, (uint32_t)(g_bk.combo > 5 ? 5 : g_bk.combo)); strcat(cb, nb2);
        gfx_draw_text_centered(&font_micro, LCD_W / 2, 54, cb, rgb565(255, 210, 75), 240);
    }

    if (g_paused || g_gameover)
        draw_game_overlay(g_gameover ? L(lang, "Oyun Bitti", "Game Over") : L(lang, "Duraklatıldı", "Paused"),
                          g_bk.score, g_best_score[0], g_gameover, accent, lang);
}

/* ============================================================================
 *  GAME 2: TETRIX GLASS (FULL 10x20 LIQUID GLASS TETRIS)
 * ============================================================================ */
#define TX_W  10
#define TX_H  20
#define TX_CS 14
#define TX_X0 12
#define TX_Y0 64

/* 7 Tetrominoes x 4 rotations, encoded as 4 (x,y) pairs in 4x4 box */
static const uint16_t TX_SHAPES[7][4] = {
    { 0x0F00, 0x2222, 0x00F0, 0x4444 }, /* I */
    { 0x6600, 0x6600, 0x6600, 0x6600 }, /* O */
    { 0x4E00, 0x4640, 0x0E40, 0x4C40 }, /* T */
    { 0x6C00, 0x4620, 0x06C0, 0x8C40 }, /* S */
    { 0xC600, 0x2640, 0x0C60, 0x4C80 }, /* Z */
    { 0x8E00, 0x6440, 0x0E20, 0x44C0 }, /* J */
    { 0x2E00, 0x4460, 0x0E80, 0xC440 }, /* L */
};

static const uint16_t TX_PAL[8] = {
    0x0000,
    0x3EDF, /* I - Cyan */
    0xFEE5, /* O - Gold */
    0xB35F, /* T - Purple */
    0x3EC9, /* S - Mint Green */
    0xF9CA, /* Z - Coral Red */
    0x451F, /* J - System Blue */
    0xFD04, /* L - Amber Orange */
};

static struct {
    uint8_t  board[TX_H][TX_W];
    int      cur_t, cur_r, cur_x, cur_y;
    int      next_t;
    uint8_t  bag[7];
    int      bag_pos;
    uint32_t score;
    int      lines;
    int      level;
    int      grav_acc;
    int      flash_mask;
    int      flash_ticks;
} g_tx;

static int tx_bag_next(void)
{
    if (g_tx.bag_pos >= 7) {
        for (int i = 0; i < 7; i++) g_tx.bag[i] = (uint8_t)i;
        for (int i = 6; i > 0; i--) {
            int j = (int)(grng() % (uint32_t)(i + 1));
            uint8_t tmp = g_tx.bag[i]; g_tx.bag[i] = g_tx.bag[j]; g_tx.bag[j] = tmp;
        }
        g_tx.bag_pos = 0;
    }
    return g_tx.bag[g_tx.bag_pos++];
}

static int tx_fits(int t, int rot, int px, int py)
{
    uint16_t m = TX_SHAPES[t][rot & 3];
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            if (m & (0x8000u >> (r * 4 + c))) {
                int bx = px + c, by = py + r;
                if (bx < 0 || bx >= TX_W || by >= TX_H) return 0;
                if (by >= 0 && g_tx.board[by][bx]) return 0;
            }
        }
    }
    return 1;
}

static void tx_spawn(void)
{
    g_tx.cur_t = g_tx.next_t;
    g_tx.next_t = tx_bag_next();
    g_tx.cur_r = 0;
    g_tx.cur_x = 3;
    g_tx.cur_y = 0;
    g_tx.grav_acc = 0;
    if (!tx_fits(g_tx.cur_t, g_tx.cur_r, g_tx.cur_x, g_tx.cur_y))
        g_gameover = 1;
}

static void tx_start(void)
{
    memset(&g_tx, 0, sizeof(g_tx));
    g_tx.bag_pos = 7;
    g_tx.level   = 1;
    g_tx.next_t  = tx_bag_next();
    g_paused     = 0;
    g_gameover   = 0;
    parts_clear();
    tx_spawn();
}

static void tx_lock_piece(void)
{
    uint16_t m = TX_SHAPES[g_tx.cur_t][g_tx.cur_r & 3];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            if (m & (0x8000u >> (r * 4 + c))) {
                int bx = g_tx.cur_x + c, by = g_tx.cur_y + r;
                if (by >= 0 && by < TX_H && bx >= 0 && bx < TX_W)
                    g_tx.board[by][bx] = (uint8_t)(g_tx.cur_t + 1);
            }

    /* Check full rows */
    int mask = 0;
    for (int r = 0; r < TX_H; r++) {
        int full = 1;
        for (int c = 0; c < TX_W; c++) if (!g_tx.board[r][c]) { full = 0; break; }
        if (full) mask |= (1 << r);
    }
    if (mask) {
        g_tx.flash_mask = mask;
        g_tx.flash_ticks = 5;
    } else {
        tx_spawn();
    }
}

static void tx_collapse_rows(void)
{
    int cleared = 0;
    for (int r = TX_H - 1; r >= 0; r--) {
        if (g_tx.flash_mask & (1 << r)) {
            cleared++;
            parts_burst(TX_X0 + 70, TX_Y0 + r * TX_CS + 7, 0xFFFF, 6);
        }
    }
    int dst = TX_H - 1;
    for (int r = TX_H - 1; r >= 0; r--) {
        if (!(g_tx.flash_mask & (1 << r))) {
            if (dst != r) memcpy(g_tx.board[dst], g_tx.board[r], TX_W);
            dst--;
        }
    }
    while (dst >= 0) memset(g_tx.board[dst--], 0, TX_W);

    static const uint32_t PTS[5] = { 0, 100, 300, 500, 800 };
    g_tx.score += PTS[cleared > 4 ? 4 : cleared] * (uint32_t)g_tx.level;
    g_tx.lines += cleared;
    g_tx.level = 1 + g_tx.lines / 10;
    if (g_tx.level > 15) g_tx.level = 15;
    if (g_tx.score > g_best_score[1]) g_best_score[1] = g_tx.score;
    g_tx.flash_mask = 0;
    tx_spawn();
}

static void tx_step(void)
{
    if (g_tx.flash_ticks > 0) {
        g_tx.flash_ticks--;
        if (g_tx.flash_ticks == 0) tx_collapse_rows();
        return;
    }
    int period = 20 - g_tx.level;
    if (period < 3) period = 3;
    g_tx.grav_acc++;
    if (g_tx.grav_acc >= period) {
        g_tx.grav_acc = 0;
        if (tx_fits(g_tx.cur_t, g_tx.cur_r, g_tx.cur_x, g_tx.cur_y + 1)) {
            g_tx.cur_y++;
        } else {
            tx_lock_piece();
        }
    }
}

static void tx_render(uint16_t accent, int lang)
{
    gfx_blit_wallpaper();
    /* Top minimal header */
    gfx_glass_panel(10, 12, LCD_W - 20, 36, 10, 0, 152, 0, accent);
    gfx_draw_chevron(22, 30, -1, rgb565(225, 232, 245), 225);
    gfx_draw_text_centered(&font_title, LCD_W / 2, 22, "Tetrix Glass", 0xFFFF, 255);

    /* Main 10x20 playfield glass well */
    gfx_glass_panel(TX_X0 - 4, TX_Y0 - 4, TX_W * TX_CS + 8, TX_H * TX_CS + 8, 10, 0, 188, 0, accent);
    /* Ultra-subtle optical grid lines */
    for (int c = 1; c < TX_W; c++)
        gfx_fill_rect_alpha(TX_X0 + c * TX_CS, TX_Y0, 1, TX_H * TX_CS, 0xFFFF, 14);
    for (int r = 1; r < TX_H; r++)
        gfx_fill_rect_alpha(TX_X0, TX_Y0 + r * TX_CS, TX_W * TX_CS, 1, 0xFFFF, 14);

    /* Placed blocks */
    for (int r = 0; r < TX_H; r++) {
        int fl = (g_tx.flash_ticks > 0 && (g_tx.flash_mask & (1 << r)));
        for (int c = 0; c < TX_W; c++) {
            uint8_t v = g_tx.board[r][c];
            if (!v) continue;
            draw_glass_block(TX_X0 + c * TX_CS + 1, TX_Y0 + r * TX_CS + 1,
                             TX_CS - 2, TX_CS - 2, 3, fl ? 0xFFFF : TX_PAL[v], 238);
        }
    }

    /* Ghost & active piece */
    if (!g_tx.flash_ticks && !g_gameover) {
        int gy = g_tx.cur_y;
        while (tx_fits(g_tx.cur_t, g_tx.cur_r, g_tx.cur_x, gy + 1)) gy++;
        uint16_t m = TX_SHAPES[g_tx.cur_t][g_tx.cur_r & 3];
        uint16_t pc = TX_PAL[g_tx.cur_t + 1];
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 4; c++) {
                if (!(m & (0x8000u >> (r * 4 + c)))) continue;
                int bx = TX_X0 + (g_tx.cur_x + c) * TX_CS + 1;
                if (gy != g_tx.cur_y)
                    gfx_fill_round_rect(bx, TX_Y0 + (gy + r) * TX_CS + 1, TX_CS - 2, TX_CS - 2, 3, pc, 48);
                draw_glass_block(bx, TX_Y0 + (g_tx.cur_y + r) * TX_CS + 1, TX_CS - 2, TX_CS - 2, 3, pc, 248);
            }
        }
    }

    /* Right side Apple Glass HUD cards */
    int rx = 162, rw = 70;
    /* NEXT preview */
    gfx_glass_panel(rx, 60, rw, 74, 10, 0, 150, 0, accent);
    gfx_draw_text_centered(&font_micro, rx + rw / 2, 68, L(lang, "SIRADAKİ", "NEXT"), rgb565(180, 188, 204), 220);
    uint16_t nm = TX_SHAPES[g_tx.next_t][0];
    uint16_t nc = TX_PAL[g_tx.next_t + 1];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            if (nm & (0x8000u >> (r * 4 + c)))
                draw_glass_block(rx + 12 + c * 11, 86 + r * 11, 10, 10, 2, nc, 240);

    char buf[12];
    /* SCORE */
    gfx_glass_panel(rx, 142, rw, 52, 10, 0, 150, 0, accent);
    gfx_draw_text_centered(&font_micro, rx + rw / 2, 150, L(lang, "SKOR", "SCORE"), rgb565(180, 188, 204), 220);
    g_u32(buf, g_tx.score);
    gfx_draw_text_centered(&font_body, rx + rw / 2, 168, buf, 0xFFFF, 255);

    /* LEVEL & LINES */
    gfx_glass_panel(rx, 202, rw, 70, 10, 0, 150, 0, accent);
    gfx_draw_text_centered(&font_micro, rx + rw / 2, 210, L(lang, "SEVİYE", "LEVEL"), rgb565(180, 188, 204), 220);
    g_u32(buf, (uint32_t)g_tx.level);
    gfx_draw_text_centered(&font_body, rx + rw / 2, 224, buf, accent, 255);
    gfx_draw_text_centered(&font_micro, rx + rw / 2, 244, L(lang, "SATIR", "LINES"), rgb565(180, 188, 204), 210);
    g_u32(buf, (uint32_t)g_tx.lines);
    gfx_draw_text_centered(&font_micro, rx + rw / 2, 257, buf, 0xFFFF, 240);

    /* BEST */
    gfx_glass_panel(rx, 280, rw, 52, 10, 0, 150, 0, accent);
    gfx_draw_text_centered(&font_micro, rx + rw / 2, 288, L(lang, "EN İYİ", "BEST"), rgb565(180, 188, 204), 220);
    g_u32(buf, g_best_score[1]);
    gfx_draw_text_centered(&font_micro, rx + rw / 2, 307, buf, 0xFFFF, 245);

    parts_step_and_draw(g_paused || g_gameover);

    if (g_paused || g_gameover)
        draw_game_overlay(g_gameover ? L(lang, "Oyun Bitti", "Game Over") : L(lang, "Duraklatıldı", "Paused"),
                          g_tx.score, g_best_score[1], g_gameover, accent, lang);
}

/* ============================================================================
 *  GAME 3: STARWING (30 FPS LIQUID GLASS SPACE SHOOTER WITH BOSSES & EMP)
 * ============================================================================ */
#define SW_MAX_PBUL  18
#define SW_MAX_EBUL  16
#define SW_MAX_ENEM  10
#define SW_MAX_STARS 28

typedef struct { int16_t x, y, vx, vy; uint8_t active; } SwBullet;
typedef struct {
    int16_t x, y, vx, vy;
    uint8_t type;    /* 1=scout, 2=interceptor, 3=cruiser */
    int8_t  hp;
    uint8_t fire_cd;
    uint8_t phase;
    uint8_t active;
} SwEnemy;

static struct {
    int16_t  ship_x;
    int8_t   ship_bank;
    int      lives;
    int      weapon_lv; /* 1..3 */
    int      shield;    /* 0..1 */
    int      emp;       /* 0..3 */
    int      emp_ring;  /* 0=off, >0 expanding radius */
    int      invuln;
    int      fire_cd;
    int      wave;
    int      wave_kills;
    int      spawn_cd;
    uint32_t score;
    /* Boss state */
    int      boss_active;
    int16_t  boss_x, boss_y, boss_vx;
    int      boss_hp, boss_max_hp;
    int      boss_cd;
    /* Starfield */
    int16_t  sx[SW_MAX_STARS], sy[SW_MAX_STARS];
    uint8_t  sp[SW_MAX_STARS];
    /* Upgrade capsule */
    int16_t  ux, uy;
    uint8_t  utype, uactive; /* 1=Weapon, 2=Shield, 3=EMP */
    SwBullet pb[SW_MAX_PBUL];
    SwBullet eb[SW_MAX_EBUL];
    SwEnemy  en[SW_MAX_ENEM];
} g_sw;

static void sw_start(void)
{
    memset(&g_sw, 0, sizeof(g_sw));
    g_sw.ship_x    = LCD_W / 2;
    g_sw.lives     = 3;
    g_sw.weapon_lv = 1;
    g_sw.shield    = 1;
    g_sw.emp       = 2;
    g_sw.wave      = 1;
    for (int i = 0; i < SW_MAX_STARS; i++) {
        g_sw.sx[i] = (int16_t)(grng() % LCD_W);
        g_sw.sy[i] = (int16_t)(grng() % LCD_H);
        g_sw.sp[i] = (uint8_t)(1 + (i % 3));
    }
    g_paused   = 0;
    g_gameover = 0;
    parts_clear();
}

static void sw_spawn_pb(int x, int y, int vx, int vy)
{
    for (int i = 0; i < SW_MAX_PBUL; i++) {
        if (!g_sw.pb[i].active) {
            g_sw.pb[i].active = 1;
            g_sw.pb[i].x = (int16_t)x; g_sw.pb[i].y = (int16_t)y;
            g_sw.pb[i].vx = (int16_t)vx; g_sw.pb[i].vy = (int16_t)vy;
            break;
        }
    }
}

static void sw_spawn_eb(int x, int y, int vx, int vy)
{
    for (int i = 0; i < SW_MAX_EBUL; i++) {
        if (!g_sw.eb[i].active) {
            g_sw.eb[i].active = 1;
            g_sw.eb[i].x = (int16_t)x; g_sw.eb[i].y = (int16_t)y;
            g_sw.eb[i].vx = (int16_t)vx; g_sw.eb[i].vy = (int16_t)vy;
            break;
        }
    }
}

static void sw_hit_player(void)
{
    if (g_sw.invuln > 0) return;
    if (g_sw.shield) {
        g_sw.shield = 0;
        g_sw.invuln = 35;
        parts_burst(g_sw.ship_x, 336, rgb565(64, 225, 200), 10);
        return;
    }
    g_sw.lives--;
    g_sw.invuln = 45;
    if (g_sw.weapon_lv > 1) g_sw.weapon_lv--;
    parts_burst(g_sw.ship_x, 336, rgb565(255, 95, 75), 14);
    if (g_sw.lives <= 0) g_gameover = 1;
}

static void sw_trigger_emp(void)
{
    if (g_sw.emp <= 0 || g_sw.emp_ring > 0) return;
    g_sw.emp--;
    g_sw.emp_ring = 12;
    /* Clear all enemy bullets & damage all foes! */
    for (int i = 0; i < SW_MAX_EBUL; i++) g_sw.eb[i].active = 0;
    for (int i = 0; i < SW_MAX_ENEM; i++) {
        if (!g_sw.en[i].active) continue;
        g_sw.en[i].hp = (int8_t)(g_sw.en[i].hp - 3);
        if (g_sw.en[i].hp <= 0) {
            g_sw.en[i].active = 0;
            g_sw.score += 60;
            g_sw.wave_kills++;
            parts_burst(g_sw.en[i].x, g_sw.en[i].y, rgb565(80, 215, 255), 8);
        }
    }
    if (g_sw.boss_active) {
        g_sw.boss_hp -= 10;
        parts_burst(g_sw.boss_x, g_sw.boss_y, rgb565(80, 215, 255), 12);
    }
    if (g_sw.score > g_best_score[2]) g_best_score[2] = g_sw.score;
}

static void sw_step(void)
{
    /* Starfield parallax */
    for (int i = 0; i < SW_MAX_STARS; i++) {
        g_sw.sy[i] = (int16_t)(g_sw.sy[i] + g_sw.sp[i] * 2);
        if (g_sw.sy[i] >= LCD_H) { g_sw.sy[i] = 44; g_sw.sx[i] = (int16_t)(grng() % LCD_W); }
    }

    if (g_sw.ship_bank > 0) g_sw.ship_bank--;
    else if (g_sw.ship_bank < 0) g_sw.ship_bank++;
    if (g_sw.invuln > 0) g_sw.invuln--;
    if (g_sw.emp_ring > 0) {
        g_sw.emp_ring += 16;
        if (g_sw.emp_ring > 260) g_sw.emp_ring = 0;
    }

    /* Auto-fire plasma cannons */
    if (g_sw.fire_cd > 0) g_sw.fire_cd--;
    else {
        g_sw.fire_cd = (g_sw.weapon_lv >= 3) ? 5 : 6;
        int sx = g_sw.ship_x, sy = 324;
        if (g_sw.weapon_lv == 1) {
            sw_spawn_pb(sx - 6, sy, 0, -10);
            sw_spawn_pb(sx + 6, sy, 0, -10);
        } else if (g_sw.weapon_lv == 2) {
            sw_spawn_pb(sx, sy - 4, 0, -11);
            sw_spawn_pb(sx - 8, sy, -2, -10);
            sw_spawn_pb(sx + 8, sy, +2, -10);
        } else {
            sw_spawn_pb(sx - 5, sy - 4, 0, -11);
            sw_spawn_pb(sx + 5, sy - 4, 0, -11);
            sw_spawn_pb(sx - 10, sy, -3, -10);
            sw_spawn_pb(sx + 10, sy, +3, -10);
        }
    }

    /* Upgrade drop */
    if (g_sw.uactive) {
        g_sw.uy = (int16_t)(g_sw.uy + 3);
        int dx = g_sw.ux - g_sw.ship_x; if (dx < 0) dx = -dx;
        if (g_sw.uy >= 322 && g_sw.uy <= 350 && dx < 20) {
            if (g_sw.utype == 1 && g_sw.weapon_lv < 3) g_sw.weapon_lv++;
            else if (g_sw.utype == 2) g_sw.shield = 1;
            else if (g_sw.utype == 3 && g_sw.emp < 3) g_sw.emp++;
            g_sw.score += 75;
            if (g_sw.score > g_best_score[2]) g_best_score[2] = g_sw.score;
            parts_burst(g_sw.ux, g_sw.uy, 0xFFFF, 8);
            g_sw.uactive = 0;
        } else if (g_sw.uy > LCD_H) {
            g_sw.uactive = 0;
        }
    }

    /* Spawn Boss every 3rd wave, else regular wave enemies */
    if (!g_sw.boss_active) {
        if (g_sw.wave % 3 == 0) {
            g_sw.boss_active = 1;
            g_sw.boss_x = LCD_W / 2;
            g_sw.boss_y = 40;
            g_sw.boss_vx = 2;
            g_sw.boss_max_hp = 36 + g_sw.wave * 8;
            g_sw.boss_hp = g_sw.boss_max_hp;
            g_sw.boss_cd = 25;
        } else {
            if (g_sw.spawn_cd > 0) g_sw.spawn_cd--;
            else {
                g_sw.spawn_cd = (g_sw.wave > 5) ? 16 : (26 - g_sw.wave * 2);
                for (int i = 0; i < SW_MAX_ENEM; i++) {
                    if (!g_sw.en[i].active) {
                        uint32_t r = grng() % 100u;
                        g_sw.en[i].active = 1;
                        g_sw.en[i].x = (int16_t)(24 + (grng() % (LCD_W - 48)));
                        g_sw.en[i].y = 48;
                        g_sw.en[i].phase = (uint8_t)(grng() & 31);
                        if (r < 50) {
                            g_sw.en[i].type = 1; g_sw.en[i].hp = 1; g_sw.en[i].vy = 3; g_sw.en[i].fire_cd = 55;
                        } else if (r < 82) {
                            g_sw.en[i].type = 2; g_sw.en[i].hp = 2; g_sw.en[i].vy = 2; g_sw.en[i].fire_cd = 30;
                        } else {
                            g_sw.en[i].type = 3; g_sw.en[i].hp = 4; g_sw.en[i].vy = 1; g_sw.en[i].fire_cd = 38;
                        }
                        break;
                    }
                }
            }
            if (g_sw.wave_kills >= 8 + g_sw.wave * 2) {
                g_sw.wave++;
                g_sw.wave_kills = 0;
            }
        }
    } else {
        /* Boss AI */
        if (g_sw.boss_y < 92) g_sw.boss_y = (int16_t)(g_sw.boss_y + 2);
        else {
            g_sw.boss_x = (int16_t)(g_sw.boss_x + g_sw.boss_vx);
            if (g_sw.boss_x < 48 || g_sw.boss_x > LCD_W - 48) g_sw.boss_vx = (int16_t)-g_sw.boss_vx;
            if (g_sw.boss_cd > 0) g_sw.boss_cd--;
            else {
                g_sw.boss_cd = 26;
                sw_spawn_eb(g_sw.boss_x - 24, g_sw.boss_y + 16, -1, 5);
                sw_spawn_eb(g_sw.boss_x,      g_sw.boss_y + 18,  0, 6);
                sw_spawn_eb(g_sw.boss_x + 24, g_sw.boss_y + 16, +1, 5);
            }
        }
    }

    /* Step player bullets */
    for (int i = 0; i < SW_MAX_PBUL; i++) {
        if (!g_sw.pb[i].active) continue;
        g_sw.pb[i].x = (int16_t)(g_sw.pb[i].x + g_sw.pb[i].vx);
        g_sw.pb[i].y = (int16_t)(g_sw.pb[i].y + g_sw.pb[i].vy);
        if (g_sw.pb[i].y < 46 || g_sw.pb[i].x < 0 || g_sw.pb[i].x >= LCD_W) {
            g_sw.pb[i].active = 0; continue;
        }
        /* Hit Boss */
        if (g_sw.boss_active) {
            int dx = g_sw.pb[i].x - g_sw.boss_x; if (dx < 0) dx = -dx;
            int dy = g_sw.pb[i].y - g_sw.boss_y; if (dy < 0) dy = -dy;
            if (dx < 34 && dy < 18) {
                g_sw.pb[i].active = 0;
                g_sw.boss_hp--;
                parts_burst(g_sw.pb[i].x, g_sw.pb[i].y, rgb565(255, 195, 70), 3);
                if (g_sw.boss_hp <= 0) {
                    g_sw.boss_active = 0;
                    g_sw.score += 500;
                    g_sw.wave++;
                    g_sw.wave_kills = 0;
                    if (g_sw.score > g_best_score[2]) g_best_score[2] = g_sw.score;
                    parts_burst(g_sw.boss_x, g_sw.boss_y, rgb565(255, 120, 60), 20);
                    if (!g_sw.uactive) {
                        g_sw.uactive = 1; g_sw.ux = g_sw.boss_x; g_sw.uy = g_sw.boss_y;
                        g_sw.utype = (uint8_t)(1 + (grng() % 3));
                    }
                }
                continue;
            }
        }
        /* Hit Enemies */
        for (int e = 0; e < SW_MAX_ENEM; e++) {
            if (!g_sw.en[e].active) continue;
            int dx = g_sw.pb[i].x - g_sw.en[e].x; if (dx < 0) dx = -dx;
            int dy = g_sw.pb[i].y - g_sw.en[e].y; if (dy < 0) dy = -dy;
            int rad = (g_sw.en[e].type == 3) ? 16 : 11;
            if (dx < rad && dy < rad) {
                g_sw.pb[i].active = 0;
                g_sw.en[e].hp--;
                if (g_sw.en[e].hp <= 0) {
                    g_sw.en[e].active = 0;
                    g_sw.wave_kills++;
                    g_sw.score += (g_sw.en[e].type == 3) ? 120 : (g_sw.en[e].type == 2 ? 60 : 35);
                    if (g_sw.score > g_best_score[2]) g_best_score[2] = g_sw.score;
                    parts_burst(g_sw.en[e].x, g_sw.en[e].y, rgb565(255, 145, 55), 8);
                    if (!g_sw.uactive && (g_sw.en[e].type == 3 || (grng() % 100u) < 14u)) {
                        g_sw.uactive = 1; g_sw.ux = g_sw.en[e].x; g_sw.uy = g_sw.en[e].y;
                        g_sw.utype = (uint8_t)(1 + (grng() % 3));
                    }
                } else {
                    parts_burst(g_sw.pb[i].x, g_sw.pb[i].y, 0xFFFF, 3);
                }
                break;
            }
        }
    }

    /* Step Enemies */
    for (int e = 0; e < SW_MAX_ENEM; e++) {
        if (!g_sw.en[e].active) continue;
        g_sw.en[e].phase++;
        g_sw.en[e].y = (int16_t)(g_sw.en[e].y + g_sw.en[e].vy);
        if (g_sw.en[e].type == 1) {
            g_sw.en[e].x = (int16_t)(g_sw.en[e].x + (((g_sw.en[e].phase & 16) ? 2 : -2)));
            if (g_sw.en[e].x < 16) g_sw.en[e].x = 16;
            if (g_sw.en[e].x > LCD_W - 16) g_sw.en[e].x = LCD_W - 16;
        }
        if (g_sw.en[e].fire_cd > 0) g_sw.en[e].fire_cd--;
        else if (g_sw.en[e].y < 240) {
            g_sw.en[e].fire_cd = (g_sw.en[e].type == 2) ? 38 : 48;
            int aim = (g_sw.ship_x > g_sw.en[e].x + 20) ? 2 : (g_sw.ship_x < g_sw.en[e].x - 20 ? -2 : 0);
            sw_spawn_eb(g_sw.en[e].x, g_sw.en[e].y + 8, aim, 5);
        }
        int dx = g_sw.en[e].x - g_sw.ship_x; if (dx < 0) dx = -dx;
        int dy = g_sw.en[e].y - 336; if (dy < 0) dy = -dy;
        if (dx < 16 && dy < 16) {
            g_sw.en[e].active = 0;
            sw_hit_player();
        } else if (g_sw.en[e].y > LCD_H + 14) {
            g_sw.en[e].active = 0;
        }
    }

    /* Step Enemy Bullets */
    for (int i = 0; i < SW_MAX_EBUL; i++) {
        if (!g_sw.eb[i].active) continue;
        g_sw.eb[i].x = (int16_t)(g_sw.eb[i].x + g_sw.eb[i].vx);
        g_sw.eb[i].y = (int16_t)(g_sw.eb[i].y + g_sw.eb[i].vy);
        if (g_sw.eb[i].y > LCD_H || g_sw.eb[i].x < 0 || g_sw.eb[i].x >= LCD_W) {
            g_sw.eb[i].active = 0; continue;
        }
        int dx = g_sw.eb[i].x - g_sw.ship_x; if (dx < 0) dx = -dx;
        int dy = g_sw.eb[i].y - 336; if (dy < 0) dy = -dy;
        if (dx < 11 && dy < 12) {
            g_sw.eb[i].active = 0;
            sw_hit_player();
        }
    }
}

static void sw_render(uint16_t accent, int lang)
{
    /* Deep space obsidian backdrop + parallax starfield */
    gfx_fill_rect_alpha(0, 0, LCD_W, LCD_H, rgb565(6, 8, 14), 255);
    for (int i = 0; i < SW_MAX_STARS; i++) {
        int b = 100 + g_sw.sp[i] * 50;
        gfx_fill_rect_alpha(g_sw.sx[i], g_sw.sy[i], g_sw.sp[i] > 2 ? 2 : 1, g_sw.sp[i] > 2 ? 2 : 1,
                            rgb565(b, b + 10, b + 28), 210);
    }

    /* EMP Shockwave Ring */
    if (g_sw.emp_ring > 0)
        gfx_stroke_circle_aa(g_sw.ship_x, 336, g_sw.emp_ring, 2, rgb565(75, 225, 255), 210);

    /* Boss Dreadnought */
    if (g_sw.boss_active) {
        int bx = g_sw.boss_x, by = g_sw.boss_y;
        draw_glass_block(bx - 34, by - 10, 68, 20, 6, rgb565(138, 42, 62), 240);
        draw_glass_block(bx - 16, by - 16, 32, 30, 7, rgb565(215, 65, 88), 248);
        gfx_fill_circle_aa(bx, by, 6, rgb565(255, 215, 85), 255);
        /* Boss HP glass bar */
        int hp_pm = (g_sw.boss_hp * 1000) / (g_sw.boss_max_hp ? g_sw.boss_max_hp : 1);
        gfx_glass_progress(36, 52, LCD_W - 72, 5, hp_pm, rgb565(255, 78, 95));
    }

    /* Enemies */
    for (int e = 0; e < SW_MAX_ENEM; e++) {
        if (!g_sw.en[e].active) continue;
        int ex = g_sw.en[e].x, ey = g_sw.en[e].y;
        if (g_sw.en[e].type == 1) {
            draw_glass_block(ex - 9, ey - 6, 18, 12, 4, rgb565(255, 92, 118), 235);
            gfx_fill_circle_aa(ex, ey + 2, 2, 0xFFFF, 230);
        } else if (g_sw.en[e].type == 2) {
            draw_glass_block(ex - 11, ey - 7, 22, 14, 5, rgb565(255, 165, 42), 240);
            gfx_fill_rect_alpha(ex - 3, ey + 5, 6, 4, rgb565(255, 230, 120), 230);
        } else {
            draw_glass_block(ex - 15, ey - 9, 30, 18, 6, rgb565(155, 112, 255), 245);
            gfx_fill_circle_aa(ex, ey, 4, 0xFFFF, 240);
        }
    }

    /* Upgrade crate */
    if (g_sw.uactive) {
        static const char *UL[4] = { "", "T", "S", "E" };
        static const uint16_t UC[4] = { 0, 0x3EDF, 0x3EC9, 0xFD04 };
        draw_glass_block(g_sw.ux - 9, g_sw.uy - 9, 18, 18, 6, UC[g_sw.utype], 245);
        gfx_draw_text_centered(&font_micro, g_sw.ux, g_sw.uy - 5, UL[g_sw.utype], 0xFFFF, 255);
    }

    /* Bullets */
    for (int i = 0; i < SW_MAX_PBUL; i++)
        if (g_sw.pb[i].active)
            gfx_fill_round_rect(g_sw.pb[i].x - 1, g_sw.pb[i].y - 5, 3, 10, 1, rgb565(92, 220, 255), 250);
    for (int i = 0; i < SW_MAX_EBUL; i++)
        if (g_sw.eb[i].active)
            gfx_fill_circle_aa(g_sw.eb[i].x, g_sw.eb[i].y, 3, rgb565(255, 92, 82), 250);

    /* Player Starfighter (Titanium Liquid Glass Craft) */
    if ((g_sw.invuln & 2) == 0) {
        int sx = g_sw.ship_x, sy = 336;
        /* Twin thruster flames */
        gfx_fill_round_rect(sx - 6, sy + 9, 4, 8 + (g_sw.fire_cd & 3), 2, rgb565(64, 185, 255), 225);
        gfx_fill_round_rect(sx + 2, sy + 9, 4, 8 + (g_sw.fire_cd & 3), 2, rgb565(64, 185, 255), 225);
        /* Swept delta wings */
        draw_glass_block(sx - 15, sy + 1, 30, 9, 4, rgb565(170, 182, 204), 240);
        /* Sleek central fuselage + sapphire canopy */
        draw_glass_block(sx - 5, sy - 13, 10, 24, 5, 0xFFFF, 250);
        gfx_fill_round_rect(sx - 2, sy - 6, 4, 9, 2, rgb565(64, 175, 255), 245);
        if (g_sw.shield)
            gfx_stroke_circle_aa(sx, sy, 20, 1, rgb565(64, 225, 200), 195);
    }

    parts_step_and_draw(g_paused || g_gameover);

    /* Top compact frosted glass HUD */
    gfx_glass_panel(6, 8, LCD_W - 12, 34, 10, 0, 148, 0, accent);
    char wv[12], sc[16], nb[12];
    strcpy(wv, "W"); g_u32(nb, (uint32_t)g_sw.wave); strcat(wv, nb);
    gfx_draw_text(&font_micro, 16, 20, wv, accent, 250);
    g_u32(sc, g_sw.score);
    gfx_draw_text_centered(&font_title, LCD_W / 2, 16, sc, 0xFFFF, 255);
    /* Right: Lives (red) + EMP (amber) */
    for (int i = 0; i < g_sw.lives; i++)
        gfx_fill_circle_aa(LCD_W - 18 - i * 9, 20, 3, rgb565(255, 86, 108), 245);
    for (int i = 0; i < g_sw.emp; i++)
        gfx_fill_round_rect(LCD_W - 21 - i * 9, 29, 6, 4, 2, rgb565(255, 185, 45), 240);

    if (g_paused || g_gameover)
        draw_game_overlay(g_gameover ? L(lang, "Oyun Bitti", "Game Over") : L(lang, "Duraklatıldı", "Paused"),
                          g_sw.score, g_best_score[2], g_gameover, accent, lang);
}

/* ============================================================================
 *  GAMES HUB (APPLE ARCADE DARK LIQUID GLASS LAUNCHER)
 * ============================================================================ */
static void draw_game_thumb(int idx, int x, int y)
{
    gfx_fill_round_rect(x, y, 56, 56, 11, rgb565(14, 18, 28), 235);
    if (idx == 0) {
        /* Brickout mini art */
        static const uint16_t rc[3] = { 0xF9CA, 0xFD24, 0x3D9F };
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++)
                draw_glass_block(x + 6 + c * 15, y + 8 + r * 8, 13, 6, 2, rc[r], 240);
        gfx_fill_circle_aa(x + 34, y + 36, 3, 0xFFFF, 255);
        draw_glass_block(x + 14, y + 44, 28, 5, 2, rgb565(230, 236, 248), 248);
    } else if (idx == 1) {
        /* Tetrix mini art */
        draw_glass_block(x + 10, y + 34, 11, 11, 2, 0x3EDF, 240);
        draw_glass_block(x + 22, y + 34, 11, 11, 2, 0x3EDF, 240);
        draw_glass_block(x + 34, y + 34, 11, 11, 2, 0xFD04, 240);
        draw_glass_block(x + 34, y + 22, 11, 11, 2, 0xFD04, 240);
        draw_glass_block(x + 16, y + 12, 11, 11, 2, 0xB35F, 245);
        draw_glass_block(x + 28, y + 12, 11, 11, 2, 0xB35F, 245);
        draw_glass_block(x + 22, y + 23, 11, 11, 2, 0xB35F, 245);
    } else {
        /* Starwing mini art */
        gfx_fill_rect_alpha(x + 10, y + 12, 2, 2, 0xFFFF, 180);
        gfx_fill_rect_alpha(x + 44, y + 18, 2, 2, 0xFFFF, 180);
        draw_glass_block(x + 20, y + 10, 16, 9, 3, rgb565(255, 82, 108), 240);
        gfx_fill_round_rect(x + 27, y + 22, 2, 8, 1, rgb565(80, 220, 255), 245);
        draw_glass_block(x + 16, y + 38, 24, 7, 3, rgb565(180, 192, 212), 245);
        draw_glass_block(x + 24, y + 31, 8, 16, 3, 0xFFFF, 255);
    }
}

static void render_hub(uint16_t accent, int lang)
{
    gfx_blit_wallpaper();
    /* Header */
    gfx_glass_panel(10, 27, LCD_W - 20, 28, 10, 0, 138, 0, accent);
    gfx_draw_chevron(22, 41, -1, rgb565(228, 234, 246), 235);
    gfx_draw_text_centered(&font_title, LCD_W / 2, 33, L(lang, "Oyunlar", "Games"), 0xFFFF, 255);
    gfx_draw_text_right(&font_micro, LCD_W - 18, 36, "Arcade", rgb565(190, 198, 212), 220);

    const char *names[3] = { "Brickout Pro", "Tetrix Glass", "Starwing" };
    const char *subs[3]  = {
        L(lang, "Arkanoid • 5 Seviye", "Arkanoid • 5 Levels"),
        L(lang, "Blok Bulmaca • 7-Bag", "Block Puzzle • 7-Bag"),
        L(lang, "Uzay Savaşı • Boss", "Space Arcade • Boss")
    };

    for (int i = 0; i < 3; i++) {
        int cy = 68 + i * 98;
        int sel = (g_hub_sel == i);
        gfx_glass_panel(12, cy, LCD_W - 24, 86, 13, 0, 134, sel, accent);
        draw_game_thumb(i, 24, cy + 15);
        gfx_draw_text(&font_title, 92, cy + 18, names[i], 0xFFFF, 255);
        gfx_draw_text(&font_micro, 92, cy + 39, subs[i], rgb565(192, 200, 216), 225);

        char bstr[24];
        if (g_best_score[i] > 0) {
            char nb[12]; g_u32(nb, g_best_score[i]);
            strcpy(bstr, L(lang, "En İyi ", "Best "));
            strcat(bstr, nb);
        } else {
            strcpy(bstr, L(lang, "Oyna", "Play"));
        }
        int pw = gfx_measure_text(&font_micro, bstr) + 18;
        gfx_fill_round_rect(92, cy + 56, pw, 18, 7, sel ? accent : 0xFFFF, sel ? 215 : 32);
        gfx_draw_text(&font_micro, 101, cy + 60, bstr, 0xFFFF, 250);
    }
}

/* ============================================================================
 *  PUBLIC API
 * ============================================================================ */
void games_init(void)
{
    g_mode = GAME_ID_HUB;
    g_hub_sel = 0;
    g_paused = 0;
    g_gameover = 0;
}

void games_enter_hub(void)
{
    g_mode = GAME_ID_HUB;
    g_paused = 0;
    g_gameover = 0;
}

void games_launch(int game_id, uint32_t now_ms)
{
    g_paused = 0;
    g_gameover = 0;
    g_last_step_ms = now_ms;
    if (game_id == GAME_ID_BRICKOUT) { g_mode = GAME_ID_BRICKOUT; bk_start(); }
    else if (game_id == GAME_ID_TETRIX) { g_mode = GAME_ID_TETRIX; tx_start(); }
    else if (game_id == GAME_ID_STARWING) { g_mode = GAME_ID_STARWING; sw_start(); }
    else { g_mode = GAME_ID_HUB; }
}

int games_is_in_hub(void)
{
    return (g_mode == GAME_ID_HUB);
}

int games_is_active_loop(void)
{
    return (g_mode != GAME_ID_HUB && !g_paused && !g_gameover);
}

int games_tick(const InputState *in, uint32_t now_ms, int lang, int landscape)
{
    (void)lang;
    uint32_t p = in->pressed;
    int sc = in->scroll;

    if (g_mode == GAME_ID_HUB) {
        if (p & BTN_MENU) return 1; /* Exit to Home */
        int d = sc;
        if (p & BTN_RIGHT) d += 1;
        if (p & BTN_LEFT)  d -= 1;
        if (d != 0) {
            g_hub_sel = (g_hub_sel + d) % 3;
            if (g_hub_sel < 0) g_hub_sel += 3;
        }
        if (p & BTN_SELECT) {
            g_last_step_ms = now_ms;
            if (g_hub_sel == 0) { g_mode = GAME_ID_BRICKOUT; bk_start(); }
            else if (g_hub_sel == 1) { g_mode = GAME_ID_TETRIX; tx_start(); }
            else { g_mode = GAME_ID_STARWING; sw_start(); }
        }
        return 0;
    }

    /* Pause / Game Over modal handling across all 3 games */
    if (g_paused || g_gameover) {
        if (p & BTN_MENU) { g_mode = GAME_ID_HUB; g_paused = 0; g_gameover = 0; return 0; }
        if (p & (BTN_SELECT | BTN_PLAY)) {
            if (g_gameover) {
                if (g_mode == GAME_ID_BRICKOUT) bk_start();
                else if (g_mode == GAME_ID_TETRIX) tx_start();
                else sw_start();
            } else {
                g_paused = 0;
            }
            g_last_step_ms = now_ms;
        }
        return 0;
    }

    /* Active Game Inputs (supports both Portrait & Sideways Landscape hold!) */
    if (p & BTN_MENU) { g_paused = 1; return 0; }

    if (g_mode == GAME_ID_BRICKOUT) {
        if (p & BTN_PLAY) { g_paused = 1; return 0; }
        int move = sc * 12;
        if (p & BTN_RIGHT) move += 18;
        if (p & BTN_LEFT)  move -= 18;
        if (move != 0) {
            g_bk.paddle_x += move;
            if (g_bk.paddle_x < 10) g_bk.paddle_x = 10;
            if (g_bk.paddle_x + g_bk.paddle_w > LCD_W - 10) g_bk.paddle_x = LCD_W - 10 - g_bk.paddle_w;
        }
        if (p & BTN_SELECT) {
            int launched = 0;
            for (int b = 0; b < BK_MAX_BALLS; b++) {
                if (g_bk.balls[b].active && g_bk.balls[b].stuck) {
                    g_bk.balls[b].stuck = 0;
                    launched = 1;
                }
            }
            if (!launched) g_paused = 1;
        }
        if ((now_ms - g_last_step_ms) >= 33u) {
            g_last_step_ms = now_ms;
            bk_step();
        }
    } else if (g_mode == GAME_ID_TETRIX) {
        int dx = (sc > 0 ? 1 : (sc < 0 ? -1 : 0));
        int want_rot  = (p & BTN_SELECT) != 0;
        int want_drop = (p & BTN_PLAY) != 0;
        if (landscape) {
            /* Sideways wheel: phys Right (12h) = Rotate, phys Left (6h) = Hard Drop, Wheel = Move L/R! */
            if (p & BTN_RIGHT) want_rot = 1;
            if (p & BTN_LEFT)  want_drop = 1;
        } else {
            if (p & BTN_RIGHT) dx = 1;
            if (p & BTN_LEFT)  dx = -1;
        }
        if (dx != 0 && !g_tx.flash_ticks && tx_fits(g_tx.cur_t, g_tx.cur_r, g_tx.cur_x + dx, g_tx.cur_y))
            g_tx.cur_x += dx;

        if (want_rot && !g_tx.flash_ticks) {
            int nr = (g_tx.cur_r + 1) & 3;
            static const int KICKS[5] = { 0, -1, 1, -2, 2 };
            for (int k = 0; k < 5; k++) {
                if (tx_fits(g_tx.cur_t, nr, g_tx.cur_x + KICKS[k], g_tx.cur_y)) {
                    g_tx.cur_x += KICKS[k];
                    g_tx.cur_r = nr;
                    break;
                }
            }
        }
        if (want_drop && !g_tx.flash_ticks) {
            int drop = 0;
            while (tx_fits(g_tx.cur_t, g_tx.cur_r, g_tx.cur_x, g_tx.cur_y + 1)) {
                g_tx.cur_y++; drop++;
            }
            g_tx.score += (uint32_t)(drop * 2);
            if (g_tx.score > g_best_score[1]) g_best_score[1] = g_tx.score;
            tx_lock_piece();
        }
        if ((now_ms - g_last_step_ms) >= 40u) {
            g_last_step_ms = now_ms;
            tx_step();
        }
    } else if (g_mode == GAME_ID_STARWING) {
        if (p & BTN_PLAY) { g_paused = 1; return 0; }
        int move = sc * 12;
        if (p & BTN_RIGHT) move += 18;
        if (p & BTN_LEFT)  move -= 18;
        if (move != 0) {
            g_sw.ship_x = (int16_t)(g_sw.ship_x + move);
            if (g_sw.ship_x < 18) g_sw.ship_x = 18;
            if (g_sw.ship_x > LCD_W - 18) g_sw.ship_x = LCD_W - 18;
            g_sw.ship_bank = (move > 0) ? 4 : -4;
        }
        if (p & BTN_SELECT) sw_trigger_emp();
        if ((now_ms - g_last_step_ms) >= 33u) {
            g_last_step_ms = now_ms;
            sw_step();
        }
    }
    return 0;
}

static void render_landscape_arcade(uint16_t accent, int lang, uint16_t *scratch_fb)
{
    /* Render live portrait frame (suppressing portrait overlay), snapshot to scratch_fb */
    int saved_p = g_paused, saved_g = g_gameover;
    g_paused = 0; g_gameover = 0;
    if (g_mode == GAME_ID_BRICKOUT) bk_render(accent, lang);
    else if (g_mode == GAME_ID_TETRIX) tx_render(accent, lang);
    else sw_render(accent, lang);
    g_paused = saved_p; g_gameover = saved_g;

    memcpy(scratch_fb, g_fb, sizeof(g_fb));

    /* Sleek 2009 Dark Titanium 376x240 Widescreen Arcade Cabinet */
    gfx_land_vgrad(0, 0, 376, 240, rgb565(18, 22, 30), rgb565(8, 10, 14));

    /* Center playfield bezel — exact aspect-matched crop per game (no duplicate portrait HUD!) */
    int bx = 102, by = 4, bw = 172, bh = 232;
    int sx0 = 6, sw = 228, sy0 = 50, sh = 318;
    if (g_mode == GAME_ID_TETRIX) {
        /* Crop strictly the crisp 10x20 Tetrix board (x=10..154, y=62..346) at true 1:2 aspect! */
        sx0 = 10; sw = 144; sy0 = 62; sh = 284;
        bx = 128; bw = 120;
    }
    gfx_land_rect(bx - 2, by - 2, bw + 4, bh + 4, rgb565(56, 64, 80));
    for (int dy = 0; dy < bh; dy++) {
        int sy = sy0 + (dy * sh) / bh;
        const uint16_t *srow = scratch_fb + sy * LCD_W;
        int px = 239 - (by + dy);
        for (int dx = 0; dx < bw; dx++) {
            int sx = sx0 + (dx * sw) / bw;
            g_fb[bx + dx][px] = srow[sx];
        }
    }

    /* Left Telemetry Wing (lx = 6..96) */
    const char *title = (g_mode == GAME_ID_BRICKOUT) ? "BRICKOUT"
                      : (g_mode == GAME_ID_TETRIX)   ? "TETRIX" : "STARWING";
    uint32_t score = (g_mode == GAME_ID_BRICKOUT) ? g_bk.score
                   : (g_mode == GAME_ID_TETRIX)   ? g_tx.score : g_sw.score;
    uint32_t best  = g_best_score[(g_mode >= 1 && g_mode <= 3) ? (g_mode - 1) : 0];
    int lv         = (g_mode == GAME_ID_BRICKOUT) ? g_bk.level
                   : (g_mode == GAME_ID_TETRIX)   ? g_tx.level : g_sw.wave;
    int sub_val    = (g_mode == GAME_ID_BRICKOUT) ? g_bk.lives
                   : (g_mode == GAME_ID_TETRIX)   ? g_tx.lines : g_sw.lives;
    const char *sub_k = (g_mode == GAME_ID_TETRIX) ? L(lang, "SATIR", "LINES") : L(lang, "CAN", "LIVES");

    char nb[16];
    gfx_land_text(&font_ui_sm_bold, 10, 14, title, accent);
    gfx_land_rect(10, 32, 82, 1, rgb565(48, 56, 70));

    gfx_land_text(&font_micro, 10, 44, L(lang, "SKOR", "SCORE"), rgb565(146, 156, 178));
    g_u32(nb, score);
    gfx_land_text(&font_ui_md_bold, 10, 58, nb, 0xFFFF);

    gfx_land_text(&font_micro, 10, 90, L(lang, "EN İYİ", "BEST"), rgb565(146, 156, 178));
    g_u32(nb, best);
    gfx_land_text(&font_ui_sm_bold, 10, 104, nb, rgb565(198, 210, 232));

    gfx_land_text(&font_micro, 10, 134, (g_mode == GAME_ID_STARWING) ? L(lang, "DALGA", "WAVE") : L(lang, "SEVİYE", "LEVEL"), rgb565(146, 156, 178));
    g_u32(nb, (uint32_t)lv);
    gfx_land_text(&font_ui_sm_bold, 10, 148, nb, accent);

    gfx_land_text(&font_micro, 10, 178, sub_k, rgb565(146, 156, 178));
    g_u32(nb, (uint32_t)sub_val);
    gfx_land_text(&font_ui_sm_bold, 10, 192, nb, rgb565(250, 108, 122));

    /* Right Controls Wing (lx = 282..370) */
    gfx_land_text(&font_micro, 284, 16, L(lang, "KONTROLLER", "CONTROLS"), accent);
    gfx_land_rect(284, 32, 84, 1, rgb565(48, 56, 70));
    gfx_land_text(&font_micro, 284, 46, L(lang, "Tekerlek:", "Wheel:"), 0xFFFF);
    gfx_land_text(&font_micro, 284, 60, L(lang, "Sağ / Sol", "Left / Right"), rgb565(168, 178, 198));
    gfx_land_text(&font_micro, 284, 86, "Select:", 0xFFFF);
    gfx_land_text(&font_micro, 284, 100,
        (g_mode == GAME_ID_TETRIX) ? L(lang, "Döndür", "Rotate")
        : (g_mode == GAME_ID_STARWING) ? "EMP" : L(lang, "Fırlat", "Launch"),
        rgb565(168, 178, 198));
    if (g_mode == GAME_ID_TETRIX) {
        gfx_land_text(&font_micro, 284, 126, "Play / Alt:", 0xFFFF);
        gfx_land_text(&font_micro, 284, 140, L(lang, "Hızlı İndir", "Hard Drop"), rgb565(168, 178, 198));
    }
    gfx_land_text(&font_micro, 284, 170, "Menu:", 0xFFFF);
    gfx_land_text(&font_micro, 284, 184, L(lang, "Duraklat", "Pause"), rgb565(168, 178, 198));

    if (g_paused || g_gameover) {
        gfx_land_rect_a(0, 0, 376, 240, 0x0000, 165);
        gfx_land_rect(88, 54, 200, 132, rgb565(20, 24, 34));
        gfx_land_rect(88, 54, 200, 1, accent);
        gfx_land_rect(88, 185, 200, 1, accent);
        gfx_land_text_centered(&font_ui_md_bold, 188, 68, 180,
            g_gameover ? L(lang, "Oyun Bitti", "Game Over") : L(lang, "Duraklatıldı", "Paused"), 0xFFFF);
        g_u32(nb, score);
        gfx_land_text_centered(&font_ui_sm_bold, 188, 98, 180, nb, accent);
        gfx_land_rect(108, 124, 160, 24, accent);
        gfx_land_text_centered(&font_ui_sm_bold, 188, 129, 150,
            g_gameover ? L(lang, "Sel: Tekrar Oyna", "Sel: Play Again")
                       : L(lang, "Sel: Devam Et", "Sel: Resume"), 0xFFFF);
        gfx_land_text_centered(&font_micro, 188, 158, 180,
            L(lang, "Menu: Oyunlardan Çık", "Menu: Quit Game"), rgb565(180, 190, 210));
    }
}

void games_render(uint16_t accent, int lang, uint32_t now_ms, int landscape, uint16_t *scratch_fb)
{
    (void)now_ms;
    if (landscape && g_mode != GAME_ID_HUB && scratch_fb) {
        render_landscape_arcade(accent, lang, scratch_fb);
        return;
    }
    switch (g_mode) {
    case GAME_ID_HUB:      render_hub(accent, lang); break;
    case GAME_ID_BRICKOUT: bk_render(accent, lang); break;
    case GAME_ID_TETRIX:   tx_render(accent, lang); break;
    case GAME_ID_STARWING: sw_render(accent, lang); break;
    }
}

#ifdef HOST_SIM
void games_sim_set_mode(int game_id)
{
    g_mode = game_id;
    g_paused = 0;
    g_gameover = 0;
    if (game_id == GAME_ID_HUB) {
        g_best_score[0] = 1840; g_best_score[1] = 4200; g_best_score[2] = 2650;
    } else if (game_id == GAME_ID_BRICKOUT) {
        bk_start();
        g_bk.balls[0].stuck = 0;
        for (int i = 0; i < 42; i++) bk_step();
    } else if (game_id == GAME_ID_TETRIX) {
        tx_start();
        /* Seed realistic mid-game playfield */
        static const uint8_t demo[4][10] = {
            { 1, 1, 0, 0, 3, 3, 2, 2, 0, 7 },
            { 4, 4, 5, 0, 6, 3, 2, 2, 7, 7 },
            { 6, 4, 5, 5, 6, 6, 1, 1, 1, 7 },
            { 6, 6, 4, 5, 3, 3, 3, 0, 2, 2 },
        };
        for (int r = 0; r < 4; r++) memcpy(g_tx.board[16 + r], demo[r], 10);
        g_tx.cur_y = 6; g_tx.score = 1640; g_tx.lines = 12; g_tx.level = 2; g_best_score[1] = 4200;
    } else if (game_id == GAME_ID_STARWING) {
        sw_start();
        g_sw.wave = 3; g_sw.weapon_lv = 2; g_sw.score = 1480; g_best_score[2] = 2650;
        for (int i = 0; i < 36; i++) sw_step();
    }
}
#endif
