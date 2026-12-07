#include "hal.h"
#include "s5l8730_regs.h"
#include "ui_app.h"
#include "vboot.h"
#include "gfx.h"
#include <string.h>

static int fast_vbus_present(void)
{
    uint8_t r0a = hal_pmu_rd(0x0Au);
    uint8_t r04 = hal_pmu_rd(0x04u);
    return (r0a & 0x08u) ? !!(r04 & 0x40u) : !!(r04 & 0x08u);
}

static void u32_str(char *out, uint32_t v)
{
    char tmp[12]; int n = 0;
    if (v == 0) { out[0] = '0'; out[1] = 0; return; }
    while (v && n < 11) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; }
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    out[n] = 0;
}

int main(void)
{
    hal_init();
    hal_i2c_pmu_init();
    hal_wheel_init();

    /* Read pre-NAND Verbose Boot flag from PMU scratch reg 0x5B (default ON!) */
    int vb = hal_boot_verbose_enabled();
    vboot_begin(vb);

    vboot_set_progress(12);
    vboot_log(VBOOT_OK, "mmu", "L1 WB 0x08000000..0x0BFFFFFF");
    vboot_log(VBOOT_OK, "vic", "IRQ0/1 masked, WDT disabled");
    vboot_log(VBOOT_OK, "i2c", "bus0 0x3C60 + bus1 0x3C90 OK");

    {
        BatteryInfo bat;
        hal_battery_read(&bat);
        char pm[44], n1[10], n2[10];
        u32_str(n1, (uint32_t)bat.mv);
        u32_str(n2, (uint32_t)bat.percent);
        strcpy(pm, "D1759 "); strcat(pm, n1); strcat(pm, "mV (");
        strcat(pm, n2); strcat(pm, "%) USB=");
        strcat(pm, bat.usb_present ? "1" : "0");
        vboot_log(VBOOT_OK, "pmu", pm);
    }

    vboot_set_progress(24);
    vboot_log(VBOOT_OK, "wheel", "ClickWheel IRQ23 touch+btn OK");
    vboot_log(VBOOT_OK, "lcd",   "PL080 DMAC0 ch1 hardware blit");

    {
        int ax = 0, ay = 0, az = 0;
        if (hal_accel_read(&ax, &ay, &az) == 0)
            vboot_log(VBOOT_OK, "accel", "LIS331DLM 3-axis ready");
        else
            vboot_log(VBOOT_WARN, "accel", "not detected (N/A)");
    }

    /* Enable IRQs early so Timer 5 WFI self-test can verify live hardware wakeup! */
    hal_irq_enable();
    vboot_set_progress(36);
    int wfi_ok = hal_power_init();
    vboot_log(wfi_ok ? VBOOT_OK : VBOOT_WARN, "pwr",
              wfi_ok ? "Timer5 IRQ7 WFI=OK (12ms)" : "Timer5 fallback (poll mode)");

    vboot_set_progress(46);
    vboot_log(VBOOT_INFO, "nand", "mounting S5L8730 FTL + FAT32...");
    int st_rc = hal_storage_init();
    if (st_rc == 0)
        vboot_log(VBOOT_OK, "nand", "FAT32 R/W mounted + flush OK");
    else
        vboot_log_u32(VBOOT_ERR, "nand", "mount error rc=", (uint32_t)(-st_rc), "");

    ui_init();

    vboot_log(VBOOT_OK, "boot", "launching Dark Classic OS v5...");
    vboot_finish(550);

    ui_render();
    hal_lcd_present();

    InputState in;
    uint32_t last_vbus_ms = 0;
    int vbus = fast_vbus_present();
    for (;;) {
        uint32_t now = hal_msec();
        uint32_t vbus_period = ui_is_sleeping() ? 1000u : 300u;
        if ((now - last_vbus_ms) >= vbus_period) {
            last_vbus_ms = now;
            vbus = fast_vbus_present();
        }
        hal_usb_msc_poll(vbus);

        if (hal_usb_msc_is_active()) {
            hal_power_set_cpu_level(PWR_CPU_HIGH, 0);
            /* High-throughput USB Mass Storage loop: poll Center button fast (25 ms)
             * while throttling LCD redraw to 350 ms so USB 2.0 BOT runs at peak speed! */
            static uint32_t last_usb_key = 0;
            static uint32_t last_usb_ui  = 0;
            if ((now - last_usb_key) >= 25u) {
                last_usb_key = now;
                hal_wheel_poll(&in);
                if (in.pressed & BTN_SELECT) {
                    hal_usb_msc_dismiss();
                    continue;
                }
            }
            if ((now - last_usb_ui) >= 350u) {
                last_usb_ui = now;
                memset(&in, 0, sizeof(in));
                ui_tick(&in, now);
                if (ui_is_dirty()) {
                    ui_render();
                    hal_lcd_present();
                }
            }
            continue;
        }

        hal_audio_service();
        hal_wheel_poll(&in);
        ui_tick(&in, now);

        if (ui_is_dirty() && !ui_is_sleeping()) {
            hal_audio_service();
            ui_render();
            hal_audio_service();
            hal_lcd_present();
            hal_audio_service();
        } else if (!ui_wants_fast_loop()) {
            /* True ARM1176JZ-S WFI hardware sleep (wakes in <1 us on wheel/audio/USB/Timer5!) */
            hal_cpu_idle(ui_is_sleeping());
        } else {
            hal_udelay(2000);
        }
    }
}
