#include "hal.h"
#include "s5l8730_regs.h"

#define PMU_BUS  0
#define PMU_ADDR 0xE6u

#define I2C_WAIT_US 50000u

static uint32_t i2c_err_count = 0;

static int i2c_wait_pending(int bus)
{
    uint32_t start = USEC_TIMER;
    while ((IICCON(bus) & 0x10u) == 0) {
        if ((uint32_t)(USEC_TIMER - start) > I2C_WAIT_US) {
            i2c_err_count++;
            return -1;
        }
    }
    return 0;
}

static int i2c_wait_stop(int bus)
{
    uint32_t start = USEC_TIMER;
    while ((IICSTAT(bus) & (1u << 5)) != 0) {
        if ((uint32_t)(USEC_TIMER - start) > I2C_WAIT_US) {
            i2c_err_count++;
            return -1;
        }
    }
    return 0;
}

static void i2c_wait_unk10(int bus)
{
    uint32_t start = USEC_TIMER;
    while (IICUNK10(bus) != 0) {
        if ((uint32_t)(USEC_TIMER - start) > 10000u) {
            i2c_err_count++;
            return;
        }
    }
}

static void i2c_controller_init(int bus)
{
    i2c_wait_unk10(bus); IICADD(bus) = 0x40;
    i2c_wait_unk10(bus); IICUNK14(bus) = 1;
    i2c_wait_unk10(bus); IICUNK18(bus) = 0;
    i2c_wait_unk10(bus); IICSTAT(bus) = 0x80;
    i2c_wait_unk10(bus); IICCON(bus) = 0;
    i2c_wait_unk10(bus); IICSTAT(bus) = 0;
    i2c_wait_unk10(bus); IICDS(bus) = 0x40;
    i2c_wait_unk10(bus); IICCON(bus) = 0x181;
    i2c_wait_unk10(bus); IICSTAT(bus) = 0x10;
    i2c_wait_unk10(bus); IICUNK28(bus) = 0;
}

int hal_i2c_probe(int bus, uint8_t dev8)
{
    int ack = 0;
    IICDS(bus) = dev8 & ~1u;
    IICSTAT(bus) = 0xF0;
    IICCON(bus) = 0xB7;
    if (i2c_wait_pending(bus) == 0) {
        ack = ((IICSTAT(bus) & 1u) == 0) ? 1 : 0;
    }
    IICSTAT(bus) = 0xD0;
    IICCON(bus) = 0xB7;
    i2c_wait_stop(bus);
    return ack;
}

int hal_i2c_write(int bus, uint8_t dev8, int reg, const uint8_t *data, int len)
{
    int rc = 0;
    IICDS(bus) = dev8 & ~1u;
    IICSTAT(bus) = 0xF0;
    IICCON(bus) = 0xB7;
    if (i2c_wait_pending(bus) < 0) { rc = -1; goto stop; }

    if (reg >= 0) {
        IICDS(bus) = (uint8_t)reg;
        IICCON(bus) = 0xB7;
        if (i2c_wait_pending(bus) < 0) { rc = -1; goto stop; }
    }

    for (int i = 0; i < len; i++) {
        IICDS(bus) = data[i];
        IICCON(bus) = 0xB7;
        if (i2c_wait_pending(bus) < 0) { rc = -1; goto stop; }
    }

stop:
    IICSTAT(bus) = 0xD0;
    IICCON(bus) = 0xB7;
    i2c_wait_stop(bus);
    return rc;
}

int hal_i2c_send_raw(int bus, uint8_t dev8, const uint8_t *data, int len)
{
    return hal_i2c_write(bus, dev8, -1, data, len);
}

int hal_i2c_read(int bus, uint8_t dev8, int reg, uint8_t *data, int len)
{
    int rc = 0;
    if (reg >= 0) {
        /* Separate write+STOP as Apple disk/OSOS does on D1759/CS42L58 */
        IICDS(bus) = dev8 & ~1u;
        IICSTAT(bus) = 0xF0;
        IICCON(bus) = 0xB7;
        if (i2c_wait_pending(bus) < 0) { rc = -1; goto stop_wr; }
        IICDS(bus) = (uint8_t)reg;
        IICCON(bus) = 0xB7;
        if (i2c_wait_pending(bus) < 0) { rc = -1; goto stop_wr; }
    stop_wr:
        IICSTAT(bus) = 0xD0;
        IICCON(bus) = 0xB7;
        i2c_wait_stop(bus);
        if (rc < 0) return rc;
    }

    IICDS(bus) = dev8 | 1u;
    IICSTAT(bus) = 0xB0;
    IICCON(bus) = 0xB7;
    if (i2c_wait_pending(bus) < 0) { rc = -1; goto stop_rd; }

    for (int i = 0; i < len; i++) {
        IICCON(bus) = (i == len - 1) ? 0x37 : 0xB7; /* NACK last byte */
        if (i2c_wait_pending(bus) < 0) { rc = -1; goto stop_rd; }
        data[i] = (uint8_t)IICDS(bus);
    }

stop_rd:
    IICSTAT(bus) = 0x90;
    IICCON(bus) = 0xB7;
    i2c_wait_stop(bus);
    return rc;
}

int hal_i2c_write_byte(int bus, uint8_t dev8, uint8_t reg, uint8_t val)
{
    return hal_i2c_write(bus, dev8, reg, &val, 1);
}

int hal_i2c_read_byte(int bus, uint8_t dev8, uint8_t reg, uint8_t *val)
{
    *val = 0xFF;
    return hal_i2c_read(bus, dev8, reg, val, 1);
}

uint8_t hal_pmu_rd(uint8_t reg)
{
    uint8_t v = 0;
    hal_i2c_read_byte(PMU_BUS, PMU_ADDR, reg, &v);
    return v;
}

void hal_pmu_wr(uint8_t reg, uint8_t val)
{
    hal_i2c_write_byte(PMU_BUS, PMU_ADDR, reg, val);
}

void hal_i2c_pmu_init(void)
{
    hw_clockgate_enable(CG_I2C0, 1);
    hw_clockgate_enable(CG_I2C0_2, 1);
    hw_clockgate_enable(CG_I2C1, 1);
    hw_clockgate_enable(CG_I2C1_2, 1);
    i2c_controller_init(0);
    i2c_controller_init(1);

    /* Clear warm flag bit 7 of reg 0x02 just like PreEfi/emCORE */
    uint8_t r2 = hal_pmu_rd(0x02);
    if (r2 & 0x80u)
        hal_pmu_wr(0x02, r2 & 0x7Fu);
}

/* ---- Backlight control via PMU reg 0x30/0x31 (emCORE backlight.c + hw_docs/backlight.md) ---- */
void hal_backlight_set(int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;

    /* Safe range: 0 = off, 1..100 maps smoothly to 0x14 .. 0xB8 (stock cold boot is 0x64, normal is 0xA0) */
    uint8_t level = (percent == 0) ? 0 : (uint8_t)(0x14 + (percent * (0xB4 - 0x14)) / 100);

    uint8_t r0a = hal_pmu_rd(0x0A);
    hal_pmu_wr(0x0A, r0a & 0x8Fu);
    hal_pmu_wr(0x30, level);
    hal_pmu_wr(0x31, level ? 0x03u : 0x02u); /* bit1 = smooth fade, bit0 = on */
    hal_pmu_wr(0x0A, r0a);
}

/* ---- PMU Real-Time Clock (hw_docs/rtc.md: binary values, epoch 2000) ---- */
void hal_rtc_read(RtcTime *t)
{
    uint8_t buf[6] = {0};
    if (hal_i2c_read(PMU_BUS, PMU_ADDR, 0x50, buf, 6) < 0) {
        t->valid = 0;
        return;
    }
    t->sec   = buf[0] & 0x3Fu;
    t->min   = buf[1];
    t->hour  = buf[2];
    t->day   = buf[3];
    t->month = buf[4];
    t->year  = (uint16_t)(2000u + buf[5]);

    if (t->hour <= 23 && t->min <= 59 && t->sec <= 59 &&
        t->month >= 1 && t->month <= 12 && t->day >= 1 && t->day <= 31 &&
        t->year >= 2000 && t->year <= 2099) {
        t->valid = 1;
    } else {
        t->valid = 0;
    }
}

void hal_rtc_write(const RtcTime *t)
{
    /* Six separate 1-byte writes 0x50..0x55; reg 0x50 ORs 0x40 (rtc.md) */
    uint8_t yr = (t->year >= 2000 && t->year <= 2099) ? (uint8_t)(t->year - 2000) : 26;
    hal_pmu_wr(0x50, (t->sec & 0x3Fu) | 0x40u);
    hal_pmu_wr(0x51, t->min % 60);
    hal_pmu_wr(0x52, t->hour % 24);
    hal_pmu_wr(0x53, t->day ? t->day : 1);
    hal_pmu_wr(0x54, t->month ? t->month : 1);
    hal_pmu_wr(0x55, yr);
}

/* ---- PMU Battery ADC (hw_docs/adc.md: channel 4 = VBAT, mV = (raw10*2000 >> 10) + 2500) ---- */
static int bat_mv_ema = 0;

void hal_battery_read(BatteryInfo *b)
{
    /* VBUS presence & charge state */
    uint8_t r0a = hal_pmu_rd(0x0A);
    uint8_t r04 = hal_pmu_rd(0x04);
    uint8_t r05 = hal_pmu_rd(0x05);
    b->usb_present = (r0a & 0x08u) ? !!(r04 & 0x40u) : !!(r04 & 0x08u);
    b->charging    = b->usb_present && ((r05 & 0x06u) != 0);

    /* Start ADC conversion on channel 4 (VBAT): reg 0x40 = 0x44 | 0x10 = 0x54 */
    hal_pmu_wr(0x40, 0x54u);
    for (int tries = 0; tries < 12; tries++) {
        hal_udelay(400);
        if ((hal_pmu_rd(0x40) & 0x10u) == 0)
            break;
    }
    uint8_t lo = hal_pmu_rd(0x41) & 0x03u;
    uint8_t hi = hal_pmu_rd(0x42);
    hal_pmu_wr(0x40, 0x40u); /* Restore idle ADC control byte (hw_docs/adc.md) */
    int raw10 = ((int)hi << 2) | (int)lo;
    int mv = 2500 + (raw10 * 2000) / 1023;

    if (mv < 2600 || mv > 4500) {
        mv = bat_mv_ema ? bat_mv_ema : 3900;
    } else if (bat_mv_ema == 0) {
        bat_mv_ema = mv;
    } else {
        bat_mv_ema = (bat_mv_ema * 3 + mv) / 4;
    }
    b->mv = bat_mv_ema;

    /* Exact Apple OSOS 15-threshold Li-Ion battery curve (hw_docs/adc.md line 79)
     * Converted from raw10 (542..790) to mV (~3560..4044 mV) with smooth interpolation */
    static const int16_t OSOS_MV[16] = {
        3480, 3560, 3589, 3636, 3653, 3673, 3687, 3712,
        3728, 3757, 3790, 3839, 3882, 3933, 3978, 4045
    };
    int pct = 100;
    if (b->mv <= OSOS_MV[0]) {
        pct = 1;
    } else if (b->mv >= OSOS_MV[15]) {
        pct = 100;
    } else {
        for (int i = 0; i < 15; i++) {
            if (b->mv <= OSOS_MV[i + 1]) {
                int base_p = (i * 100) / 15;
                int next_p = ((i + 1) * 100) / 15;
                int span   = OSOS_MV[i + 1] - OSOS_MV[i];
                pct = base_p + ((b->mv - OSOS_MV[i]) * (next_p - base_p)) / (span ? span : 1);
                break;
            }
        }
    }
    if (pct < 1) pct = 1;
    if (pct > 100) pct = 100;
    b->percent = pct;
}

/* ---- USB 500 mA Charging Budget (emCORE power.c: mode 6 after SET_CONFIGURATION) ---- */
void hal_pmu_set_usb_500ma(int enable)
{
    uint8_t r0a = hal_pmu_rd(0x0A);
    uint8_t r33 = hal_pmu_rd(0x33);
    if (enable) {
        if ((r0a & 0x03u) != 0) return; /* Never disturb shutdown/sleep bits */
        if (r0a & 0x08u) hal_pmu_wr(0x0A, (uint8_t)(r0a & ~0x08u));
        hal_pmu_wr(0x33, (uint8_t)((r33 & 0xFCu) | 0x02u)); /* 500 mA budget */
        hal_pmu_wr(0x34, 0x7Cu);                            /* Charger enabled */
    } else {
        hal_pmu_wr(0x33, (uint8_t)(r33 & 0xFCu));           /* Back to 100 mA safe limit */
    }
}

/* ---- Physical Hold Switch (PMU reg 5 bit 0: 1 = released, 0 = held) ---- */
int hal_hold_is_locked(void)
{
    uint8_t r05 = hal_pmu_rd(0x05);
    return (r05 & 0x01u) == 0;
}

/* ---- Real Hardware 3-Axis Accelerometer (hw_docs/i2c.md: I2C0 7-bit 0x09 = wire 0x12,
 *      WHO_AM_I 0x0F = 0x12; recovery write / fallback 0x32; single-byte axis reads!) ---- */
static int     g_accel_state = 0; /* 0=uninit, 1=ok, -1=absent */
static int     g_accel_powered = 1;
static uint8_t g_accel_addr  = 0;
static uint8_t g_accel_who   = 0;
static int8_t  g_accel_lx = 0, g_accel_ly = 0, g_accel_lz = 0;

void hal_accel_set_power(int on)
{
    int want = on ? 1 : 0;
    if (g_accel_state != 1 || g_accel_addr == 0 || want == g_accel_powered) return;
    /* LIS331DLM CTRL_REG1 (0x20): 0x27 = Normal 50Hz XYZ, 0x00 = Power-Down (<1 uA!) */
    hal_i2c_write_byte(0, g_accel_addr, 0x20u, want ? 0x27u : 0x00u);
    g_accel_powered = want;
}

static int accel_try_addr(uint8_t addr)
{
    if (!hal_i2c_probe(0, addr)) return 0;
    uint8_t who = 0;
    if (hal_i2c_read_byte(0, addr, 0x0Fu, &who) < 0) return 0;
    if (who == 0xFFu || who == 0x00u) return 0;
    g_accel_addr = addr;
    g_accel_who  = who;
    /* CTRL_REG1 (0x20) = 0x27: Normal mode, 50 Hz ODR, X/Y/Z enabled
     * CTRL_REG4 (0x23) = 0x00: +/-2g full scale (~64 counts = 1g in OUT_*_H) */
    hal_i2c_write_byte(0, addr, 0x20u, 0x27u);
    hal_i2c_write_byte(0, addr, 0x23u, 0x00u);
    hal_udelay(3000);
    return 1;
}

int hal_accel_read(int *ax, int *ay, int *az)
{
    if (g_accel_state < 0) return -1;
    if (g_accel_state == 0) {
        /* 1. Try verified Apple Nano 5G address 0x12 (7-bit 0x09, hw_docs/i2c.md) */
        if (!accel_try_addr(0x12u)) {
            /* 2. Apple recovery poke on 0x32 (7-bit 0x19), then re-check 0x12 and 0x32 */
            hal_i2c_write_byte(0, 0x32u, 0x20u, 0x27u);
            hal_udelay(2000);
            if (!accel_try_addr(0x12u) && !accel_try_addr(0x32u) && !accel_try_addr(0x3Au)) {
                g_accel_state = -1;
                return -1;
            }
        }
        g_accel_state = 1;
        g_accel_powered = 1;
    } else if (!g_accel_powered) {
        hal_accel_set_power(1);
    }

    /* Read OUT_X_H (0x29), OUT_Y_H (0x2B), OUT_Z_H (0x2D) as individual bytes so
     * STOP-between-transfers works identically on all LIS331DLM / LIS302 revisions! */
    uint8_t xh = 0, yh = 0, zh = 0;
    if (hal_i2c_read_byte(0, g_accel_addr, 0x29u, &xh) < 0 ||
        hal_i2c_read_byte(0, g_accel_addr, 0x2Bu, &yh) < 0 ||
        hal_i2c_read_byte(0, g_accel_addr, 0x2Du, &zh) < 0)
        return -1;

    g_accel_lx = (int8_t)xh;
    g_accel_ly = (int8_t)yh;
    g_accel_lz = (int8_t)zh;
    if (ax) *ax = (int)g_accel_lx;
    if (ay) *ay = (int)g_accel_ly;
    if (az) *az = (int)g_accel_lz;
    return 0;
}

/* Diagnostics getters shared with hal_audio.c & hal_usb_msc.c */
extern void hal_audio_fill_diag(HwDiagInfo *d);
extern uint8_t hal_usb_msc_get_state_code(void);

void hal_hw_get_diag(HwDiagInfo *out)
{
    if (!out) return;
    out->accel_addr = g_accel_addr;
    out->accel_who  = g_accel_who;
    out->ax = g_accel_lx;
    out->ay = g_accel_ly;
    out->az = g_accel_lz;
    hal_audio_fill_diag(out);
    out->usb_state = hal_usb_msc_get_state_code();
}

/* ---- Clean PMU Power Off (hw_docs/pmu.md + emCORE power.c) ---- */
void hal_power_off(void)
{
    hal_irq_disable();
    hal_pmu_wr(0x31, 0x02u);
    hal_udelay(50000);
    hal_pmu_wr(0x0A, 0x01u);
    for (;;) hal_udelay(100000);
}

/* Early pre-NAND check from PMU scratch reg 0x5B (defaults to Verbose Boot ON!) */
int hal_boot_verbose_enabled(void)
{
    uint8_t b3 = hal_pmu_rd(0x5Bu);
    if ((b3 & 0xF0u) == 0xA0u)
        return (b3 & 0x01u) ? 1 : 0;
    return 1; /* Default ON so Verbose Boot works immediately after install */
}

/* ---- Permanent Settings Persistence (FAT32 NAND primary + PMU scratch secondary) ---- */
void hal_settings_load(UserSettings *s)
{
    /* Defaults (2009 Apple Classic Dark) */
    s->wallpaper_idx = 0;
    s->accent_idx    = 0;
    s->brightness    = 78;
    s->volume        = 70;
    s->wheel_sens    = 1;
    s->audio_out     = AUDIO_OUT_AUTO;
    s->sleep_idx     = 1; /* 30s */
    s->eq_preset     = 0; /* Normal */
    s->lang          = LANG_TR;
    s->font_size     = 1; /* Normal */
    s->font_bold     = 1; /* 2009 Apple Bold */
    s->rotate_mode   = 0; /* Auto-rotate */
    s->verbose_boot  = 1; /* Live Darwin-style Verbose Boot ON */
    s->power_mode    = PWR_MODE_BALANCED; /* WFI + Balanced DVFS */

    /* Primary: persistent CRC32-verified FAT32 file /.rockbox/dark_classic.cfg on NAND!
     * Survives full power-off, battery drain, and Menu+Select hardware resets! */
    if (hal_storage_ready() && hal_settings_load_disk(s) == 0) {
        /* Keep PMU scratch 0x5B synced for next cold boot pre-NAND read */
        uint8_t b3 = (uint8_t)(0xA0u | (s->verbose_boot ? 1u : 0u) | ((s->power_mode & 0x03u) << 1));
        hal_pmu_wr(0x5Bu, b3);
        return;
    }

    /* Secondary fallback: PMU scratch regs 0x5B, 0x60..0x62 */
    uint8_t magic = hal_pmu_rd(0x61);
    if ((magic & 0xF0u) == 0xA0u) {
        uint8_t b0 = hal_pmu_rd(0x60);
        s->wallpaper_idx = b0 & 0x0Fu;
        if (s->wallpaper_idx >= 9) s->wallpaper_idx = 0;
        s->accent_idx    = (b0 >> 4) & 0x07u;
        if (s->accent_idx > 6) s->accent_idx = 0;
        s->lang          = (b0 >> 7) & 0x01u;
        s->wheel_sens    = magic & 0x03u;
        if (s->wheel_sens > 2) s->wheel_sens = 1;
        s->audio_out     = (magic >> 2) & 0x03u;
    }
    uint8_t b2 = hal_pmu_rd(0x62);
    if ((b2 & 0xE0u) == 0xA0u) {
        s->font_size   = b2 & 0x03u;
        if (s->font_size > 2) s->font_size = 1;
        s->font_bold   = (b2 >> 2) & 0x01u;
        s->rotate_mode = (b2 >> 3) & 0x03u;
        if (s->rotate_mode > 2) s->rotate_mode = 0;
    }
    uint8_t b3 = hal_pmu_rd(0x5Bu);
    if ((b3 & 0xF0u) == 0xA0u) {
        s->verbose_boot = b3 & 0x01u;
        s->power_mode   = (b3 >> 1) & 0x03u;
        if (s->power_mode > 2) s->power_mode = PWR_MODE_BALANCED;
    }
}

void hal_settings_save(const UserSettings *s)
{
    /* Write fast PMU scratch cache (0x5B is read pre-NAND at cold boot for Verbose Boot!) */
    uint8_t b0 = (uint8_t)((s->wallpaper_idx & 0x0Fu) | ((s->accent_idx & 0x07u) << 4) | ((s->lang & 1u) << 7));
    uint8_t b1 = (uint8_t)(0xA0u | (s->wheel_sens & 0x03u) | ((s->audio_out & 0x03u) << 2));
    uint8_t b2 = (uint8_t)(0xA0u | (s->font_size & 0x03u) | ((s->font_bold & 1u) << 2) | ((s->rotate_mode & 0x03u) << 3));
    uint8_t b3 = (uint8_t)(0xA0u | (s->verbose_boot ? 1u : 0u) | ((s->power_mode & 0x03u) << 1));
    hal_pmu_wr(0x60, b0);
    hal_pmu_wr(0x61, b1);
    hal_pmu_wr(0x62, b2);
    hal_pmu_wr(0x5Bu, b3);

    /* Persist permanently to /.rockbox/dark_classic.cfg + FTL flush! */
    if (hal_storage_ready() && !hal_usb_msc_is_active())
        hal_settings_save_disk(s);
}
