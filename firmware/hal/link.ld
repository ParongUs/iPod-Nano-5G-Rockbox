ENTRY(_start)

MEMORY
{
    DRAM (rwx) : ORIGIN = 0x08000000, LENGTH = 24M
}

SECTIONS
{
    .text 0x08000000 : {
        KEEP(*(.text.entry))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > DRAM

    .data : {
        *(.data .data.*)
        . = ALIGN(4);
    } > DRAM

    .bss (NOLOAD) : {
        . = ALIGN(16);
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(16);
        __bss_end = .;
    } > DRAM
}
