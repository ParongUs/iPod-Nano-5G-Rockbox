#ifndef S5L8730_REGS_H
#define S5L8730_REGS_H

#include <stdint.h>

/* ---- System Control & Clocks ---- */
#define CLKCON0    (*(volatile uint32_t *)0x3C500000u)
#define CLKCON1    (*(volatile uint32_t *)0x3C500004u)
#define CLKCON2    (*(volatile uint32_t *)0x3C500008u)
#define CLKCON3    (*(volatile uint32_t *)0x3C50000Cu)
#define CLKCON4    (*(volatile uint32_t *)0x3C500010u)
#define CLKCON5    (*(volatile uint32_t *)0x3C500014u)

#define PWRCON0    (*(volatile uint32_t *)0x3C500048u)
#define PWRCON1    (*(volatile uint32_t *)0x3C50004Cu)
#define PWRCON2    (*(volatile uint32_t *)0x3C500058u)
#define PWRCON3    (*(volatile uint32_t *)0x3C500068u)
#define PWRCON4    (*(volatile uint32_t *)0x3C50006Cu)

#define SWRCON     (*(volatile uint32_t *)0x3C500050u)
#define WDTCON     (*(volatile uint32_t *)0x3C800000u)

static inline volatile uint32_t *pwrcon_ptr(int idx)
{
    switch (idx) {
    case 0: return &PWRCON0;
    case 1: return &PWRCON1;
    case 2: return &PWRCON2;
    case 3: return &PWRCON3;
    default: return &PWRCON4;
    }
}

static inline void hw_clockgate_enable(int gate, int enable)
{
    volatile uint32_t *reg = pwrcon_ptr(gate >> 5);
    uint32_t bit = 1u << (gate & 31);
    if (enable) *reg &= ~bit;
    else        *reg |= bit;
}

/* Clock gate numbers (emCORE s5l8730.h) */
#define CG_LCD      1
#define CG_LCD_2    144
#define CG_USB_1    2       /* OTG: PWRCON0 b2 */
#define CG_USB_2    35      /* PHY: PWRCON1 b3 */
#define CG_DMAC0    11
#define CG_DMAC1    12
#define CG_WHEEL    33      /* PWRCON1 b1 */
#define CG_I2C0     36      /* PWRCON1 b4 */
#define CG_I2C0_2   139     /* PWRCON4 b11 */
#define CG_I2C1     38      /* PWRCON1 b6 */
#define CG_I2C1_2   140     /* PWRCON4 b12 */
#define CG_ECID     46      /* PWRCON1 b14 */
#define CG_I2S2     48      /* PWRCON1 b16 (audio-i2s.md: 0x3c50004c bit 16) */

/* ---- USB OTG (0x38400000), USB PHY (0x3C400000), CHIPID (0x3D100000) ---- */
#define OTG_BASE    0x38400000u
#define PHY_BASE    0x3C400000u
#define CHIPID_BASE 0x3D100000u
#define USB_PHY_REG(o) (*(volatile uint32_t *)(PHY_BASE + (o)))
#define CHIPID_REG(o)  (*(volatile uint32_t *)(CHIPID_BASE + (o)))

/* ---- Timers (hw_docs/timers-watchdog.md: Timer 4 = 1MHz usec, Timer 5 = VIC IRQ 7 tick) ---- */
#define USEC_TIMER (*(volatile uint32_t *)0x3C7000B4u)
#define T5_CON          (*(volatile uint32_t *)0x3C7000C0u)
#define T5_CMD          (*(volatile uint32_t *)0x3C7000C4u)
#define T5_DATA0        (*(volatile uint32_t *)0x3C7000C8u)
#define T5_PRE          (*(volatile uint32_t *)0x3C7000D0u)
#define TIMER_INT_STS   (*(volatile uint32_t *)0x3C700118u)
#define TIMER_INT_ALIAS (*(volatile uint32_t *)0x3C710000u)
#define IRQ_TIMER5      7

/* ---- GPIO ---- */
#define GPIOCMD    (*(volatile uint32_t *)0x3CF00240u)
#define GPIO_MEMCTRL (*(volatile uint32_t *)0x3CF00380u)
#define GPIO_PIN(port, pin) (((uint32_t)(port) << 16) | ((uint32_t)(pin) << 8))

/* ---- LCD Controller (0x38300000) ---- */
#define LCDCON     (*(volatile uint32_t *)0x38300000u)
#define LCDWCMD    (*(volatile uint32_t *)0x38300004u)
#define LCDSTATUS  (*(volatile uint32_t *)0x3830001Cu)
#define LCDWDATA   (*(volatile uint32_t *)0x38300040u)
#define LCD_MODE_CMD   0x01000C20u
#define LCD_MODE_FRAME 0x01100DB8u

/* ---- I2C Controllers (Bus 0: 0x3C600000, Bus 1: 0x3C900000) ---- */
#define IICCON(b)   (*(volatile uint32_t *)(0x3C600000u + 0x300000u * (b)))
#define IICSTAT(b)  (*(volatile uint32_t *)(0x3C600004u + 0x300000u * (b)))
#define IICADD(b)   (*(volatile uint32_t *)(0x3C600008u + 0x300000u * (b)))
#define IICDS(b)    (*(volatile uint32_t *)(0x3C60000Cu + 0x300000u * (b)))
#define IICUNK10(b) (*(volatile uint32_t *)(0x3C600010u + 0x300000u * (b)))
#define IICUNK14(b) (*(volatile uint32_t *)(0x3C600014u + 0x300000u * (b)))
#define IICUNK18(b) (*(volatile uint32_t *)(0x3C600018u + 0x300000u * (b)))
#define IICUNK28(b) (*(volatile uint32_t *)(0x3C600028u + 0x300000u * (b)))

/* ---- Click Wheel Controller (0x3C200000) ---- */
#define WHEEL00    (*(volatile uint32_t *)0x3C200000u)
#define WHEEL04    (*(volatile uint32_t *)0x3C200004u)
#define WHEEL08    (*(volatile uint32_t *)0x3C200008u)
#define WHEEL0C    (*(volatile uint32_t *)0x3C20000Cu)
#define WHEEL10    (*(volatile uint32_t *)0x3C200010u)
#define WHEELINT   (*(volatile uint32_t *)0x3C200014u)
#define WHEELRX    (*(volatile uint32_t *)0x3C200018u)
#define WHEELTX    (*(volatile uint32_t *)0x3C20001Cu)

/* ---- VIC0 / VIC1 (0x38E00000 / 0x38E01000) ---- */
#define VICIRQSTATUS(v)   (*(volatile uint32_t *)(0x38E00000u + 0x1000u * (v)))
#define VICINTSELECT(v)   (*(volatile uint32_t *)(0x38E0000Cu + 0x1000u * (v)))
#define VICINTENABLE(v)   (*(volatile uint32_t *)(0x38E00010u + 0x1000u * (v)))
#define VICINTENCLEAR(v)  (*(volatile uint32_t *)(0x38E00014u + 0x1000u * (v)))
#define VICADDRESS(v)     (*(volatile uint32_t *)(0x38E00F00u + 0x1000u * (v)))
#define VICEDGECLEAR(v)   (*(volatile uint32_t *)(0x38E02008u + 4u * (v)))

#define IRQ_DMAC0    16
#define IRQ_DMAC1    17
#define IRQ_USB_FUNC 19
#define IRQ_WHEEL    23
#define IRQ_CAMIF    57

/* ---- Camera Capture Interface (0x39900000) & MIPI/Aux (0x39A00000) ---- */
#define CAMIF_REG(off) (*(volatile uint32_t *)(0x39900000u + (off)))
#define CAMAUX_REG(off)(*(volatile uint32_t *)(0x39A00000u + (off)))

/* ---- PL080 DMAC0 (0x38200000) ---- */
#define DMAC0_BASE        0x38200000u
#define DMAC0INTSTS       (*(volatile uint32_t *)(DMAC0_BASE + 0x00u))
#define DMAC0INTTCSTS     (*(volatile uint32_t *)(DMAC0_BASE + 0x04u))
#define DMAC0INTTCCLR     (*(volatile uint32_t *)(DMAC0_BASE + 0x08u))
#define DMAC0INTERRSTS    (*(volatile uint32_t *)(DMAC0_BASE + 0x0Cu))
#define DMAC0INTERRCLR    (*(volatile uint32_t *)(DMAC0_BASE + 0x10u))
#define DMAC0RAWINTTCSTS  (*(volatile uint32_t *)(DMAC0_BASE + 0x14u))
#define DMAC0RAWINTERRSTS (*(volatile uint32_t *)(DMAC0_BASE + 0x18u))
#define DMAC0CONFIG       (*(volatile uint32_t *)(DMAC0_BASE + 0x30u))
#define DMAC0_CH(c, off)  (*(volatile uint32_t *)(DMAC0_BASE + 0x100u + 0x20u * (c) + (off)))

/* ---- I2S2 Audio Interface (0x3D400000) ---- */
#define I2S2_BASE    0x3D400000u
#define I2S2_CLKCON  (*(volatile uint32_t *)(I2S2_BASE + 0x00u))
#define I2S2_TXCON   (*(volatile uint32_t *)(I2S2_BASE + 0x04u))
#define I2S2_TXCOM   (*(volatile uint32_t *)(I2S2_BASE + 0x08u))
#define I2S2_TXFIFO_ADDR (I2S2_BASE + 0x10u)
#define I2S2_RXCON   (*(volatile uint32_t *)(I2S2_BASE + 0x30u))
#define I2S2_RXCOM   (*(volatile uint32_t *)(I2S2_BASE + 0x34u))
#define I2S2_DIV     (*(volatile uint32_t *)(I2S2_BASE + 0x40u))

/* ---- Internal HAL hooks ---- */
typedef void (*hal_irq_fn)(void);
void hal_irq_register(int irq, hal_irq_fn fn);
void hal_irq_set_enable(int irq, int enable);

void hal_dcache_clean(const void *addr, uint32_t size);
void hal_dcache_invalidate(const void *addr, uint32_t size);
void hal_dcache_clean_inv(const void *addr, uint32_t size);

/* Internal I2C helpers */
int  hal_i2c_probe(int bus, uint8_t dev8);
int  hal_i2c_write(int bus, uint8_t dev8, int reg, const uint8_t *data, int len);
int  hal_i2c_read(int bus, uint8_t dev8, int reg, uint8_t *data, int len);
int  hal_i2c_write_byte(int bus, uint8_t dev8, uint8_t reg, uint8_t val);
int  hal_i2c_read_byte(int bus, uint8_t dev8, uint8_t reg, uint8_t *val);
int  hal_i2c_send_raw(int bus, uint8_t dev8, const uint8_t *data, int len);

uint8_t hal_pmu_rd(uint8_t reg);
void    hal_pmu_wr(uint8_t reg, uint8_t val);
void    hal_pmu_set_usb_500ma(int enable);

#endif
