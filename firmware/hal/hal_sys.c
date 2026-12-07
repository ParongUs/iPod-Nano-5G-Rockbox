#include "hal.h"
#include "s5l8730_regs.h"

/* 16 KiB aligned L1 ARMv6 MMU page table in DRAM */
static uint32_t mmu_l1[4096] __attribute__((aligned(16384)));

extern uint32_t exc_vectors_start[];
extern uint32_t exc_vectors_end[];
extern void arm_enable_mmu(uint32_t l1_phys);
extern void arm_irq_enable(void);
extern void arm_irq_disable(void);

static hal_irq_fn irq_handlers[64];

void hal_mmu_init(void)
{
    /* Copy exception vectors to SRAM 0x22000000 (which VA 0x00000000 maps to) */
    volatile uint32_t *dst = (volatile uint32_t *)0x22000000u;
    const uint32_t *src = exc_vectors_start;
    uint32_t count = (uint32_t)(exc_vectors_end - exc_vectors_start);
    for (uint32_t i = 0; i < count; i++)
        dst[i] = src[i];

    /* Zero L1 table */
    for (int i = 0; i < 4096; i++)
        mmu_l1[i] = 0;

    /* Exact proven S5L8730 PreEfi / emCORE section mapping:
     * 0x4C02 = Normal non-cacheable, AP=3
     * 0x5C06 = Write-back write-allocate cacheable, AP=3 */
    mmu_l1[0x000] = 0x22004C02u; /* VA 0x00000000 -> SRAM vectors */

    /* ROM: 0x20000000..0x21FFFFFF */
    for (uint32_t i = 0; i < 32; i++)
        mmu_l1[0x200 + i] = ((0x200u + i) << 20) | 0x4C02u;

    /* SRAM: 0x22000000..0x22FFFFFF */
    for (uint32_t i = 0; i < 16; i++)
        mmu_l1[0x220 + i] = ((0x220u + i) << 20) | 0x4C02u;

    /* SDRAM cached: 0x08000000..0x0BFFFFFF (64 MiB) */
    for (uint32_t i = 0; i < 64; i++)
        mmu_l1[0x080 + i] = ((0x080u + i) << 20) | 0x5C06u;

    /* SDRAM uncached alias: 0x88000000..0x8BFFFFFF */
    for (uint32_t i = 0; i < 64; i++)
        mmu_l1[0x880 + i] = ((0x080u + i) << 20) | 0x4C02u;

    /* Peripherals: 0x38000000..0x3FFFFFFF (128 MiB) */
    for (uint32_t i = 0; i < 128; i++)
        mmu_l1[0x380 + i] = ((0x380u + i) << 20) | 0x4C02u;

    arm_enable_mmu((uint32_t)mmu_l1);
}

void hal_dcache_clean(const void *base, uint32_t size)
{
    uint32_t addr = (uint32_t)base & ~31u;
    uint32_t end = ((uint32_t)base + size + 31u) & ~31u;
    for (; addr < end; addr += 32u)
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(addr));
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" :: "r"(0));
}

void hal_dcache_invalidate(const void *base, uint32_t size)
{
    uint32_t addr = (uint32_t)base & ~31u;
    uint32_t end = ((uint32_t)base + size + 31u) & ~31u;
    for (; addr < end; addr += 32u)
        __asm__ volatile("mcr p15, 0, %0, c7, c6, 1" :: "r"(addr));
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" :: "r"(0));
}

void hal_dcache_clean_inv(const void *base, uint32_t size)
{
    uint32_t addr = (uint32_t)base & ~31u;
    uint32_t end = ((uint32_t)base + size + 31u) & ~31u;
    for (; addr < end; addr += 32u)
        __asm__ volatile("mcr p15, 0, %0, c7, c14, 1" :: "r"(addr));
    __asm__ volatile("mcr p15, 0, %0, c7, c10, 4" :: "r"(0));
}

void hal_irq_register(int irq, hal_irq_fn fn)
{
    if (irq >= 0 && irq < 64)
        irq_handlers[irq] = fn;
}

void hal_irq_set_enable(int irq, int enable)
{
    if (irq < 0 || irq >= 64) return;
    int v = irq >> 5;
    uint32_t mask = 1u << (irq & 31);
    if (enable) VICINTENABLE(v) = mask;
    else        VICINTENCLEAR(v) = mask;
}

void hal_irq_dispatch(void)
{
    volatile uint32_t d0 = VICADDRESS(0);
    volatile uint32_t d1 = VICADDRESS(1);
    (void)d0; (void)d1;

    uint32_t s0 = VICIRQSTATUS(0);
    for (int i = 0; s0; i++, s0 >>= 1) {
        if (s0 & 1u) {
            if (irq_handlers[i])
                irq_handlers[i]();
            else
                VICINTENCLEAR(0) = (1u << i);
            VICEDGECLEAR(0) = (1u << i);
        }
    }

    uint32_t s1 = VICIRQSTATUS(1);
    for (int i = 0; s1; i++, s1 >>= 1) {
        if (s1 & 1u) {
            if (irq_handlers[32 + i])
                irq_handlers[32 + i]();
            else
                VICINTENCLEAR(1) = (1u << i);
            VICEDGECLEAR(1) = (1u << i);
        }
    }

    VICADDRESS(0) = 0;
    VICADDRESS(1) = 0;
}

void hal_irq_enable(void)  { arm_irq_enable(); }
void hal_irq_disable(void) { arm_irq_disable(); }

uint32_t hal_usec(void)
{
    return USEC_TIMER;
}

/* 64-bit monotonic millisecond wrapper safe across 71-minute 32-bit usec rollover */
static uint32_t last_us_raw = 0;
static uint64_t total_us = 0;

uint32_t hal_msec(void)
{
    uint32_t now = USEC_TIMER;
    uint32_t diff = now - last_us_raw;
    last_us_raw = now;
    total_us += diff;
    return (uint32_t)(total_us / 1000u);
}

void hal_udelay(uint32_t us)
{
    uint32_t start = USEC_TIMER;
    while ((uint32_t)(USEC_TIMER - start) < us)
        __asm__ volatile("nop");
}

void hal_reboot(void)
{
    /* Always restore full core voltage & clock before software reset */
    hal_power_set_cpu_level(PWR_CPU_HIGH, 0);
    arm_irq_disable();
    WDTCON = 0;
    SWRCON = 0xA5u;
    for (;;) __asm__ volatile("nop");
}

/* ============================================================================
 *  S5L8730 HARDWARE POWER OPTIMIZATION (Timer 5 IRQ7 + ARM1176 WFI + DVFS)
 *   - hw_docs/timers-watchdog.md: Timer 5 (0x3C7000C0, VIC 7), 1 MHz tick
 *   - hw_docs/pmu.md + clocks-reset.md: safe CLKCON0 div + PMU 0x14 Vcore
 *   - Self-tests Timer 5 at boot before enabling WFI -> 0% hang risk!
 * ============================================================================ */
static volatile uint32_t g_t5_ticks       = 0;
static uint8_t           g_wfi_ready      = 0;
static uint32_t          g_t5_period_us   = 0;
static uint32_t          g_clkcon0_base   = 0x40009000u;
static uint8_t           g_vcore_orig     = 0x13u; /* 1200 mV */
static uint8_t           g_vcore_cur      = 0x13u;
static int               g_cpu_level      = PWR_CPU_HIGH;
static int               g_pwr_inited     = 0;

static void timer5_irq_handler(void)
{
    uint32_t st = TIMER_INT_ALIAS;
    TIMER_INT_STS = st | 0x00070000u;
    g_t5_ticks++;
}

static void timer5_program(uint32_t period_us)
{
    if (period_us == g_t5_period_us) return;
    g_t5_period_us = period_us;
    T5_CMD   = 0x10u;         /* reset timer 5 */
    T5_CON   = 0x1040u;       /* IRQ en bit 12 + en bit 6, OSC/2 = 12 MHz */
    T5_PRE   = 0x0Bu;         /* /12 => exact 1 MHz (1 us/tick) */
    T5_DATA0 = period_us;
    TIMER_INT_STS = 0x00070000u;
    T5_CMD   = 3u;            /* start periodic reload */
}

int hal_power_init(void)
{
    if (g_pwr_inited) return g_wfi_ready;
    g_pwr_inited = 1;

    /* Snapshot boot CLKCON0 upper bits and Vcore PMU reg 0x14 */
    g_clkcon0_base = CLKCON0 & ~0xFu;
    uint8_t vc = hal_pmu_rd(0x14u);
    if (vc >= 0x0Du && vc <= 0x18u) g_vcore_orig = vc;
    else                            g_vcore_orig = 0x13u;
    g_vcore_cur = g_vcore_orig;
    g_cpu_level = PWR_CPU_HIGH;

    /* Ensure idle Camera/ISP clock gates stay OFF until Camera app is opened */
    PWRCON0 |= (0x00020000u | 0x00040000u);
    PWRCON3 |= 0x00008000u;

    /* Arm Timer 5 on VIC line 7 and run 20 ms live self-test before enabling WFI */
    g_t5_ticks = 0;
    g_wfi_ready = 0;
    g_t5_period_us = 0;
    hal_irq_register(IRQ_TIMER5, timer5_irq_handler);
    hal_irq_set_enable(IRQ_TIMER5, 1);
    timer5_program(4000u); /* 4 ms self-test pulse */

    uint32_t t0 = USEC_TIMER;
    while ((uint32_t)(USEC_TIMER - t0) < 20000u) {
        if (g_t5_ticks > 0u) {
            g_wfi_ready = 1;
            break;
        }
    }

    if (g_wfi_ready) {
        timer5_program(12000u); /* 12 ms active WFI wakeup cadence */
    } else {
        /* Fallback safely: mask Timer 5 and never enter WFI without verified wakeup */
        T5_CMD = 0x10u;
        hal_irq_set_enable(IRQ_TIMER5, 0);
        g_t5_period_us = 0;
    }
    return g_wfi_ready;
}

void hal_cpu_idle(int deep_sleep)
{
    if (g_wfi_ready) {
        timer5_program(deep_sleep ? 100000u : 12000u);
        __asm__ volatile(
            "mov r0, #0\n"
            "mcr p15, 0, r0, c7, c10, 4\n" /* Data Synchronization Barrier */
            "mcr p15, 0, r0, c7, c0, 4\n"  /* ARM1176JZ-S Wait-For-Interrupt */
            ::: "r0", "memory"
        );
    } else {
        hal_udelay(deep_sleep ? 25000u : 8000u);
    }
}

void hal_power_set_cpu_level(int level, int allow_undervolt)
{
    if (!g_pwr_inited) return;
    if (level < PWR_CPU_LOW)  level = PWR_CPU_LOW;
    if (level > PWR_CPU_HIGH) level = PWR_CPU_HIGH;

    uint32_t want_div = (level == PWR_CPU_HIGH) ? 0u : (level == PWR_CPU_MED ? 1u : 3u);
    uint8_t  want_vc  = (level == PWR_CPU_LOW && allow_undervolt) ? 0x0Du : g_vcore_orig;

    if (level == g_cpu_level && want_vc == g_vcore_cur) return;

    /* hw_docs/pmu.md safe order: raise Vcore BEFORE raising clock; lower clock BEFORE lowering Vcore */
    if (want_vc > g_vcore_cur) {
        hal_pmu_wr(0x14u, want_vc);
        g_vcore_cur = want_vc;
        hal_udelay(300);
    }

    if (level != g_cpu_level) {
        CLKCON0 = g_clkcon0_base | want_div;
        for (int t = 0; t < 50000 && ((CLKCON0 & 0xFu) != want_div); t++)
            __asm__ volatile("nop");
        g_cpu_level = level;
    }

    if (want_vc < g_vcore_cur) {
        hal_pmu_wr(0x14u, want_vc);
        g_vcore_cur = want_vc;
    }
}

void hal_power_get_info(uint16_t *out_mhz, uint8_t *out_wfi_ok, uint16_t *out_vcore_mv)
{
    if (out_mhz) {
        uint32_t div = (CLKCON0 & 0xFu) + 1u;
        *out_mhz = (uint16_t)(275u / div);
    }
    if (out_wfi_ok) *out_wfi_ok = g_wfi_ready;
    if (out_vcore_mv) *out_vcore_mv = (uint16_t)(725u + (uint32_t)g_vcore_cur * 25u);
}

void hal_init(void)
{
    WDTCON = 0xA5A50000u;
    VICINTSELECT(0) = 0;
    VICINTSELECT(1) = 0;
    VICINTENCLEAR(0) = 0xFFFFFFFFu;
    VICINTENCLEAR(1) = 0xFFFFFFFFu;
    VICEDGECLEAR(0) = 0xFFFFFFFFu;
    VICEDGECLEAR(1) = 0xFFFFFFFFu;
    last_us_raw = USEC_TIMER;
    total_us = 0;
}

/* Freestanding string helpers missing from bootstub rbshim.c */
int strcmp(const char *a, const char *b)
{
    while (*a && (*a == *b)) { a++; b++; }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

char *strcat(char *dst, const char *src)
{
    char *p = dst;
    while (*p) p++;
    while ((*p++ = *src++)) ;
    return dst;
}
