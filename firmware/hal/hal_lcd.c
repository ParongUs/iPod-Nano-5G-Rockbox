#include "hal.h"
#include "s5l8730_regs.h"

uint16_t g_fb[LCD_H][LCD_W] __attribute__((aligned(32)));

static void lcd_wait(uint32_t mask, uint32_t val)
{
    uint32_t p = 500000u;
    while ((LCDSTATUS & mask) != val && --p)
        ;
}

static void lcd_set_mode(uint32_t mode)
{
    lcd_wait(0x2u, 0x2u);
    hal_udelay(1);
    LCDCON = mode;
}

static void lcd_cmd(uint8_t c)
{
    lcd_wait(0x10u, 0u);
    LCDWCMD = c;
}

static void lcd_data8(uint8_t b)
{
    lcd_wait(0x10u, 0u);
    LCDWDATA = b;
}

void hal_lcd_blit_rect(int x0, int y0, int x1, int y1)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= LCD_W) x1 = LCD_W - 1;
    if (y1 >= LCD_H) y1 = LCD_H - 1;
    if (x0 > x1 || y0 > y1) return;

    lcd_set_mode(LCD_MODE_CMD);
    lcd_cmd(0x2A);
    lcd_data8((uint8_t)(x0 >> 8)); lcd_data8((uint8_t)x0);
    lcd_data8((uint8_t)(x1 >> 8)); lcd_data8((uint8_t)x1);
    lcd_cmd(0x2B);
    lcd_data8((uint8_t)(y0 >> 8)); lcd_data8((uint8_t)y0);
    lcd_data8((uint8_t)(y1 >> 8)); lcd_data8((uint8_t)y1);
    lcd_cmd(0x2C);
    lcd_set_mode(LCD_MODE_FRAME);

    int w = x1 - x0 + 1;
    for (int y = y0; y <= y1; y++) {
        const uint16_t *row = &g_fb[y][x0];
        int rem = w;
        while (rem >= 4) {
            while (LCDSTATUS & 0x10u) ;
            LCDWDATA = row[0];
            while (LCDSTATUS & 0x10u) ;
            LCDWDATA = row[1];
            while (LCDSTATUS & 0x10u) ;
            LCDWDATA = row[2];
            while (LCDSTATUS & 0x10u) ;
            LCDWDATA = row[3];
            row += 4;
            rem -= 4;
        }
        while (rem-- > 0) {
            while (LCDSTATUS & 0x10u) ;
            LCDWDATA = *row++;
        }
    }
    lcd_set_mode(LCD_MODE_CMD);
}

void hal_lcd_present(void)
{
    hal_lcd_blit_rect(0, 0, LCD_W - 1, LCD_H - 1);
}

static inline void lcd_stream_span(const uint16_t *src, int n)
{
    while (n >= 4) {
        while (LCDSTATUS & 0x10u) ;
        LCDWDATA = src[0];
        while (LCDSTATUS & 0x10u) ;
        LCDWDATA = src[1];
        while (LCDSTATUS & 0x10u) ;
        LCDWDATA = src[2];
        while (LCDSTATUS & 0x10u) ;
        LCDWDATA = src[3];
        src += 4;
        n -= 4;
    }
    while (n-- > 0) {
        while (LCDSTATUS & 0x10u) ;
        LCDWDATA = *src++;
    }
}

void hal_lcd_present_slide(const uint16_t *old_fb, const uint16_t *new_fb,
                           int shift_x, int dir, int topbar_h)
{
    if (shift_x <= 0 || shift_x >= LCD_W || !old_fb || !new_fb) {
        hal_lcd_present();
        return;
    }
    if (topbar_h < 0) topbar_h = 0;
    if (topbar_h > LCD_H) topbar_h = LCD_H;

    lcd_set_mode(LCD_MODE_CMD);
    lcd_cmd(0x2A);
    lcd_data8(0); lcd_data8(0);
    lcd_data8((uint8_t)((LCD_W - 1) >> 8)); lcd_data8((uint8_t)(LCD_W - 1));
    lcd_cmd(0x2B);
    lcd_data8(0); lcd_data8(0);
    lcd_data8((uint8_t)((LCD_H - 1) >> 8)); lcd_data8((uint8_t)(LCD_H - 1));
    lcd_cmd(0x2C);
    lcd_set_mode(LCD_MODE_FRAME);

    /* Keep top status bar rock-steady with new title */
    for (int y = 0; y < topbar_h; y++)
        lcd_stream_span(new_fb + y * LCD_W, LCD_W);

    /* Horizontal slide content area with subtle 1px edge separator */
    int rem = LCD_W - shift_x;
    for (int y = topbar_h; y < LCD_H; y++) {
        const uint16_t *orow = old_fb + y * LCD_W;
        const uint16_t *nrow = new_fb + y * LCD_W;
        if (dir > 0) {
            /* Push deeper: old slides left, new enters from right */
            lcd_stream_span(orow + shift_x, rem);
            while (LCDSTATUS & 0x10u) ;
            LCDWDATA = 0x1082u; /* subtle 2009 edge shadow */
            if (shift_x > 1)
                lcd_stream_span(nrow + 1, shift_x - 1);
        } else {
            /* Pop back: new enters from left, old slides right */
            if (shift_x > 1)
                lcd_stream_span(nrow + rem, shift_x - 1);
            while (LCDSTATUS & 0x10u) ;
            LCDWDATA = 0x1082u;
            lcd_stream_span(orow, rem);
        }
    }
    lcd_set_mode(LCD_MODE_CMD);
}

void hal_lcd_present_land_slide(const uint16_t *old_fb, const uint16_t *new_fb,
                                int shift_lx, int dir)
{
    if (shift_lx <= 0 || shift_lx >= LCD_H || !old_fb || !new_fb) {
        hal_lcd_present();
        return;
    }

    lcd_set_mode(LCD_MODE_CMD);
    lcd_cmd(0x2A);
    lcd_data8(0); lcd_data8(0);
    lcd_data8((uint8_t)((LCD_W - 1) >> 8)); lcd_data8((uint8_t)(LCD_W - 1));
    lcd_cmd(0x2B);
    lcd_data8(0); lcd_data8(0);
    lcd_data8((uint8_t)((LCD_H - 1) >> 8)); lcd_data8((uint8_t)(LCD_H - 1));
    lcd_cmd(0x2C);
    lcd_set_mode(LCD_MODE_FRAME);

    /* Landscape X (lx = 0..375) maps directly onto portrait rows (y = 0..375)! */
    int rem = LCD_H - shift_lx;
    for (int y = 0; y < LCD_H; y++) {
        if (dir > 0) {
            /* Next song: old glides left, new glides in from right */
            if (y < rem)
                lcd_stream_span(old_fb + (y + shift_lx) * LCD_W, LCD_W);
            else if (y == rem) {
                for (int x = 0; x < LCD_W; x++) { while (LCDSTATUS & 0x10u) ; LCDWDATA = 0x18E3u; }
            } else
                lcd_stream_span(new_fb + (y - rem) * LCD_W, LCD_W);
        } else {
            /* Prev song: new glides in from left, old glides right */
            if (y < shift_lx - 1)
                lcd_stream_span(new_fb + (y + rem) * LCD_W, LCD_W);
            else if (y == shift_lx - 1) {
                for (int x = 0; x < LCD_W; x++) { while (LCDSTATUS & 0x10u) ; LCDWDATA = 0x18E3u; }
            } else
                lcd_stream_span(old_fb + (y - shift_lx) * LCD_W, LCD_W);
        }
    }
    lcd_set_mode(LCD_MODE_CMD);
}

void hal_lcd_present_rotate(const uint16_t *fb, int scale_pct)
{
    if (!fb || scale_pct >= 100) {
        hal_lcd_present();
        return;
    }
    if (scale_pct < 6) scale_pct = 6;

    lcd_set_mode(LCD_MODE_CMD);
    lcd_cmd(0x2A);
    lcd_data8(0); lcd_data8(0);
    lcd_data8((uint8_t)((LCD_W - 1) >> 8)); lcd_data8((uint8_t)(LCD_W - 1));
    lcd_cmd(0x2B);
    lcd_data8(0); lcd_data8(0);
    lcd_data8((uint8_t)((LCD_H - 1) >> 8)); lcd_data8((uint8_t)(LCD_H - 1));
    lcd_cmd(0x2C);
    lcd_set_mode(LCD_MODE_FRAME);

    /* 2009 Apple 3D card-flip perspective rotation squeeze/unfold! */
    int bw = (LCD_W * scale_pct) / 100;
    if (bw < 4) bw = 4;
    int bh = LCD_H - ((100 - scale_pct) * 48) / 100;
    if (bh < 60) bh = 60;
    int x0 = (LCD_W - bw) / 2;
    int x1 = x0 + bw;
    int y0 = (LCD_H - bh) / 2;
    int y1 = y0 + bh;
    const uint16_t bg = 0x0841u; /* dark studio slate */
    const uint16_t bd = 0x4A69u; /* brushed metallic card edge */

    for (int y = 0; y < LCD_H; y++) {
        if (y < y0 || y >= y1) {
            for (int x = 0; x < LCD_W; x++) { while (LCDSTATUS & 0x10u) ; LCDWDATA = bg; }
            continue;
        }
        int sy = ((y - y0) * LCD_H) / bh;
        if (sy >= LCD_H) sy = LCD_H - 1;
        const uint16_t *srow = fb + sy * LCD_W;
        int is_edge_y = (y == y0 || y == y1 - 1);

        for (int x = 0; x < x0; x++) { while (LCDSTATUS & 0x10u) ; LCDWDATA = bg; }
        for (int x = x0; x < x1; x++) {
            uint16_t c;
            if (is_edge_y || x == x0 || x == x1 - 1) {
                c = bd;
            } else {
                int sx = ((x - x0) * LCD_W) / bw;
                if (sx >= LCD_W) sx = LCD_W - 1;
                c = srow[sx];
            }
            while (LCDSTATUS & 0x10u) ;
            LCDWDATA = c;
        }
        for (int x = x1; x < LCD_W; x++) { while (LCDSTATUS & 0x10u) ; LCDWDATA = bg; }
    }
    lcd_set_mode(LCD_MODE_CMD);
}
