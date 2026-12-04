#include "hal.h"
#include "s5l8730_regs.h"

/*
 * S5L8730 Click Wheel Driver (Buttons + Capacitive Touch Scroll + Hold Switch)
 * Strictly follows verified hardware findings in vikrapivin/nano5g_hw_docs/clickwheel.md:
 *  - Async packet 0x8000001A: buttons[12:8], touched=bit30, pos=(w>>16)&0x7F (96 pos/rev)
 *  - Two-finger   0x8000005A: buttons[28:24], posA=(w>>8)&0xFF (0x7F = none)
 *  - Query reply  0x8000023A: buttons[20:16]
 *  - Hardware rule: read WHEELRX ONCE per interrupt (wait <=300us if WHEEL0C b0 lags),
 *    then acknowledge WHEELINT = 7. Never drain-loop on WHEEL0C b0!
 */

static volatile uint32_t w_pending_pressed = 0;
static volatile uint32_t w_cur_btns        = 0;
static volatile int      w_pending_scroll  = 0;
static volatile int      w_touched         = 0;
static volatile int      w_touch_pos       = 0;
static volatile uint32_t w_pkt_count       = 0;
static volatile uint32_t w_last_raw        = 0;

static int w_old_touched = 0;
static int w_old_pos     = 0;
static int w_accum       = 0;
static int w_notch_step  = 4; /* 6=low, 4=med, 2=high */
static uint32_t w_last_move_us = 0;
static int w_streak      = 0;

static void wheel_process_word(uint32_t w)
{
    if (!w) return;

    uint32_t tag8  = w & 0x800000FFu;
    uint32_t tag16 = w & 0x8000FFFFu;

    uint32_t btns = w_cur_btns;
    int has_touch = 0;
    int touched = 0;
    int pos = w_old_pos;

    if (tag8 == 0x8000001Au) {
        btns      = (w >> 8) & 0x1Fu;
        touched   = (w & 0x40000000u) ? 1 : 0;
        pos       = (int)((w >> 16) & 0x7Fu);
        if (pos >= 96) pos %= 96;
        has_touch = 1;
    } else if (tag8 == 0x8000005Au) {
        btns      = (w >> 24) & 0x1Fu;
        int pa    = (int)((w >> 8) & 0xFFu);
        int pb    = (int)((w >> 16) & 0xFFu);
        if (pa != 0x7F) {
            touched = 1;
            pos = (pa & 0x7F) % 96;
        } else if (pb != 0x7F) {
            touched = 1;
            pos = (pb & 0x7F) % 96;
        } else {
            touched = 0;
        }
        has_touch = 1;
    } else if (tag16 == 0x8000023Au) {
        btns = (w >> 16) & 0x1Fu;
    } else {
        return; /* ignore unclassified bus words */
    }

    w_last_raw = w;
    w_pkt_count++;

    /* Button rising-edge capture */
    uint32_t newly = btns & ~w_cur_btns;
    w_cur_btns = btns;
    if (newly)
        w_pending_pressed |= newly;

    /* Capacitive touch ring decoding */
    if (has_touch) {
        w_touched   = touched;
        w_touch_pos = pos;
        if (touched) {
            if (!w_old_touched) {
                /* Fresh touch-down: anchor without generating a jump */
                w_old_pos = pos;
                w_accum   = 0;
                w_streak  = 0;
            } else {
                int d = pos - w_old_pos;
                if (d < -48) d += 96;
                else if (d > 48) d -= 96;

                /* Reject single-packet glitches (>24 ticks in one packet) */
                if (d != 0 && d >= -24 && d <= 24) {
                    uint32_t now = USEC_TIMER;
                    if ((uint32_t)(now - w_last_move_us) > 180000u) {
                        w_streak = 1;
                    } else if (w_streak < 32) {
                        w_streak++;
                    }
                    w_last_move_us = now;

                    /* Slight acceleration when spinning quickly */
                    int step = w_notch_step;
                    if (w_streak > 16 && step > 2) step--;

                    w_accum += d;
                    while (w_accum >= step) {
                        w_accum -= step;
                        w_pending_scroll++;
                    }
                    while (w_accum <= -step) {
                        w_accum += step;
                        w_pending_scroll--;
                    }
                }
                w_old_pos = pos;
            }
        } else {
            w_accum  = 0;
            w_streak = 0;
        }
        w_old_touched = touched;
    }
}

/* VIC 23 Interrupt Service Routine */
static void wheel_irq_handler(void)
{
    if (WHEELINT & 1u) {
        /* Wait briefly if data-ready bit lags interrupt flag (clickwheel.md: <=300 us) */
        if ((WHEEL0C & 1u) == 0) {
            uint32_t start = USEC_TIMER;
            while ((WHEEL0C & 1u) == 0 && (uint32_t)(USEC_TIMER - start) < 300u)
                ;
        }
        uint32_t w = 0;
        if (WHEEL0C & 1u)
            w = WHEELRX;
        WHEELINT = 7u; /* Single acknowledge after one read */
        if (w)
            wheel_process_word(w);
    } else {
        WHEELINT = 7u;
    }
}

/* Synchronous button query used ONLY once at boot before enabling async IRQ */
static uint32_t wheel_sync_query(void)
{
    uint32_t saved10 = WHEEL10, data = 0;
    WHEEL10  = 0;
    WHEELINT = 1;
    WHEELINT = 1;

    WHEEL00 &= ~0x00200000u;
    hal_udelay(1000);
    WHEEL00 |= 0x00200000u;
    WHEELTX  = (0x8000023Au >> 1) | 0x80000000u;
    WHEEL04 |= 1u;

    uint32_t start = USEC_TIMER;
    while ((WHEEL0C & 8u) && (uint32_t)(USEC_TIMER - start) < 2000u)
        ;
    start = USEC_TIMER;
    while ((uint32_t)(USEC_TIMER - start) < 2000u) {
        if (WHEELINT & 1u) {
            if (WHEEL0C & 1u) break;
            WHEELINT = 1;
        }
    }
    if (WHEEL0C & 1u) data = WHEELRX;
    WHEELINT = 1;
    WHEEL10  = saved10;
    return data;
}

void hal_wheel_set_sensitivity(int level)
{
    if (level <= 0) w_notch_step = 6;
    else if (level == 1) w_notch_step = 4;
    else w_notch_step = 2;
}

void hal_wheel_init(void)
{
    /* Enable CLOCKGATE_WHEEL (PWRCON1 bit 1) */
    hw_clockgate_enable(CG_WHEEL, 1);

    /* Configure pins 10.7, 11.0, 11.1, 11.2 to function 2 (OSOS sequence) */
    GPIOCMD = GPIO_PIN(10, 7) | 2u;
    hal_udelay(1000);
    GPIOCMD = GPIO_PIN(11, 0) | 2u;
    GPIOCMD = GPIO_PIN(11, 1) | 2u;
    GPIOCMD = GPIO_PIN(11, 2) | 2u;

    /* Reset control fields, ack flags, set timing, enable RX */
    WHEEL00 &= ~0x004FFFFFu;
    WHEELINT = 7u;
    WHEEL10  = 0u;
    WHEEL08  = 0x3A980u;
    WHEEL00 |= 0x00100000u;
    WHEEL00 |= 0x00200000u;

    /* One initial sync query to sync baseline buttons */
    uint32_t init_reply = wheel_sync_query();
    if ((init_reply & 0x8000FFFFu) == 0x8000023Au) {
        w_cur_btns = (init_reply >> 16) & 0x1Fu;
        w_last_raw = init_reply;
    }

    /* Enable async receive interrupts and hook VIC 23 */
    WHEELINT = 7u;
    WHEEL10  = 1u;
    hal_irq_register(IRQ_WHEEL, wheel_irq_handler);
    hal_irq_set_enable(IRQ_WHEEL, 1);
}

static uint32_t last_fallback_word = 0;

void hal_wheel_poll(InputState *out)
{
    /* Belt-and-suspenders: if WHEELINT bit 0 is pending (even if IRQ was masked),
     * service it using the exact clickwheel.md 1-read-then-ack rule */
    if (WHEELINT & 1u) {
        hal_irq_disable();
        wheel_irq_handler();
        hal_irq_enable();
    } else if ((WHEEL0C & 1u) != 0) {
        /* Safeguard from clickwheel.md: peek once without ack if no flag pending */
        uint32_t w = WHEELRX;
        if (w && w != last_fallback_word) {
            last_fallback_word = w;
            uint32_t tag8 = w & 0x800000FFu;
            if (tag8 == 0x8000001Au || tag8 == 0x8000005Au) {
                hal_irq_disable();
                wheel_process_word(w);
                hal_irq_enable();
            }
        }
    }

    /* Check physical Hold switch */
    int held_switch = hal_hold_is_locked();

    /* Atomically drain accumulated IRQ events */
    hal_irq_disable();
    uint32_t pressed = w_pending_pressed;
    int      scroll  = w_pending_scroll;
    uint32_t cur_b   = w_cur_btns;
    int      tch     = w_touched;
    int      pos     = w_touch_pos;
    uint32_t cnt     = w_pkt_count;
    uint32_t raw     = w_last_raw;
    w_pending_pressed = 0;
    w_pending_scroll  = 0;
    hal_irq_enable();

    out->hold_locked = held_switch;
    out->pkt_count   = cnt;
    out->last_raw    = raw;

    if (held_switch) {
        /* Hold switch engaged: suppress user input */
        out->pressed   = 0;
        out->held      = 0;
        out->scroll    = 0;
        out->touched   = 0;
        out->touch_pos = pos;
    } else {
        out->pressed   = pressed;
        out->held      = cur_b;
        out->scroll    = scroll;
        out->touched   = tch;
        out->touch_pos = pos;
    }
}
