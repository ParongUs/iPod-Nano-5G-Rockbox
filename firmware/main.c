#include "hal.h"
#include "s5l8730_regs.h"
#include "ui_app.h"
#include "gfx.h"
#include <string.h>

static int fast_vbus_present(void)
{
    uint8_t r0a = hal_pmu_rd(0x0Au);
    uint8_t r04 = hal_pmu_rd(0x04u);
    return (r0a & 0x08u) ? !!(r04 & 0x40u) : !!(r04 & 0x08u);
}

int main(void)
{
    hal_init();
    hal_i2c_pmu_init();
    hal_wheel_init();

    /* Authentic 2009 Glossy Black Apple Glass Orb boot screen! */
    gfx_fill_rect(0, 0, LCD_W, LCD_H, rgb565(0, 0, 0));
    gfx_classic_tile(LCD_W / 2, LCD_H / 2, 8, 0);
    hal_lcd_present();

    hal_storage_init();
    hal_irq_enable();

    ui_init();
    ui_render();
    hal_lcd_present();

    InputState in;
    uint32_t last_vbus_ms = 0;
    int vbus = fast_vbus_present();
    for (;;) {
        uint32_t now = hal_msec();
        if ((now - last_vbus_ms) >= 250u) {
            last_vbus_ms = now;
            vbus = fast_vbus_present();
        }
        hal_usb_msc_poll(vbus);

        if (hal_usb_msc_is_active()) {
            /* High-throughput USB Mass Storage loop: service BOT continuously,
             * and allow dismissing cleanly with Center button (BTN_SELECT) to keep charging! */
            static uint32_t last_usb_ui = 0;
            if ((now - last_usb_ui) >= 80u) {
                last_usb_ui = now;
                hal_wheel_poll(&in);
                if (in.pressed & BTN_SELECT) {
                    hal_usb_msc_dismiss();
                    continue;
                }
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

        if (ui_is_dirty()) {
            hal_audio_service();
            ui_render();
            hal_audio_service();
            hal_lcd_present();
            hal_audio_service();
        } else {
            hal_udelay(8000);
        }
    }
}
