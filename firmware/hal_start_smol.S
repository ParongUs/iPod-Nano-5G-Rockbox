.syntax unified
.cpu arm1176jz-s
.arm

.section .text.entry, "ax"
.global _start
_start:
    /* SVC mode, IRQ & FIQ masked */
    cpsid   aif, #0x13

    /* Keep watchdog disabled */
    ldr     r0, =0x3C800000
    ldr     r1, =0xA5A50000
    str     r1, [r0]

    /* Mask both VICs cleanly before doing anything */
    ldr     r0, =0x38E00000
    mov     r1, #-1
    str     r1, [r0, #0x14]          /* VIC0INTENCLEAR */
    add     r2, r0, #0x1000
    str     r1, [r2, #0x14]          /* VIC1INTENCLEAR */
    add     r2, r0, #0x2000
    str     r1, [r2, #0x08]          /* VIC0 edge clear */
    str     r1, [r2, #0x0C]          /* VIC1 edge clear */
    mov     r1, #0
    str     r1, [r0, #0xF00]         /* VIC0 EOI */
    add     r2, r0, #0x1000
    str     r1, [r2, #0xF00]         /* VIC1 EOI */

    /* Compact stack placement (0x08410000..0x08440000) so 0x08440000..0x0BFFFFFF
     * provides a FULL 59.75 MiB contiguous cached SDRAM arena for SmolLM2-135M Q4_0 GS=32! */
    msr     cpsr_c, #0xD2            /* IRQ mode */
    ldr     sp, =0x08418000
    msr     cpsr_c, #0xD7            /* Abort mode */
    ldr     sp, =0x08420000
    msr     cpsr_c, #0xDB            /* Undef mode */
    ldr     sp, =0x08420000
    msr     cpsr_c, #0xD3            /* SVC mode */
    ldr     sp, =0x08440000

    /* Clear .bss */
    ldr     r0, =__bss_start
    ldr     r1, =__bss_end
    mov     r2, #0
1:
    cmp     r0, r1
    strlo   r2, [r0], #4
    blo     1b

    /* Initialize MMU + I/D-Cache + Exception Vectors at 0x22000000 */
    bl      hal_mmu_init

    /* Enter C main */
    bl      main
2:
    b       2b

/* ---- Exception Vector Table (copied to 0x22000000, mapped to VA 0x00000000) ---- */
.align 5
.global exc_vectors_start
.global exc_vectors_end
exc_vectors_start:
    ldr     pc, [pc, #24]
    ldr     pc, [pc, #24]
    ldr     pc, [pc, #24]
    ldr     pc, [pc, #24]
    ldr     pc, [pc, #24]
    ldr     pc, [pc, #24]
    ldr     pc, [pc, #24]
    ldr     pc, [pc, #24]
    .word   exc_hang
    .word   exc_hang
    .word   exc_hang
    .word   exc_hang
    .word   exc_hang
    .word   exc_hang
    .word   irq_trampoline
    .word   fiq_trampoline
exc_vectors_end:

.global irq_trampoline
irq_trampoline:
    sub     lr, lr, #4
    stmfd   sp!, {r0-r3, r12, lr}
    bl      hal_irq_dispatch
    ldmfd   sp!, {r0-r3, r12, pc}^

.global fiq_trampoline
fiq_trampoline:
    subs    pc, lr, #4

.global exc_hang
exc_hang:
    b       exc_hang

/* ---- Enable MMU + Caches helper (r0 = L1 table physical address) ---- */
.global arm_enable_mmu
arm_enable_mmu:
    mrc     p15, 0, r1, c1, c0, 0
    ldr     r2, =0x04001805
    bic     r1, r1, r2
    mcr     p15, 0, r1, c1, c0, 0

    mov     r1, #0
    mcr     p15, 0, r1, c7, c7, 0
    mcr     p15, 0, r1, c8, c7, 0
    mcr     p15, 0, r1, c7, c10, 4

    mrc     p15, 0, r1, c1, c0, 1
    orr     r1, r1, #7
    mcr     p15, 0, r1, c1, c0, 1

    mov     r1, #0
    mcr     p15, 0, r1, c2, c0, 2
    mcr     p15, 0, r0, c2, c0, 0
    ldr     r1, =0x7FFFFFFF
    mcr     p15, 0, r1, c3, c0, 0
    mov     r1, #0
    mcr     p15, 0, r1, c13, c0, 0

    mrc     p15, 0, r1, c1, c0, 0
    bic     r1, r1, #0x2200
    orr     r1, r1, #0x0100
    orr     r1, r1, #0x0005
    orr     r1, r1, #0x1800
    orr     r1, r1, #0x400000
    mcr     p15, 0, r1, c1, c0, 0
    mov     r1, #0
    mcr     p15, 0, r1, c7, c5, 4
    bx      lr

.global arm_irq_enable
arm_irq_enable:
    cpsie   i
    bx      lr

.global arm_irq_disable
arm_irq_disable:
    cpsid   i
    bx      lr

.global arm_wfi
arm_wfi:
    mov     r0, #0
    mcr     p15, 0, r0, c7, c0, 4
    bx      lr
