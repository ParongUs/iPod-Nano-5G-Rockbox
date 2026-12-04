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
    arm_irq_disable();
    WDTCON = 0;
    SWRCON = 0xA5u;
    for (;;) __asm__ volatile("nop");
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
