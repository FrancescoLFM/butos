OUTPUT_FORMAT("elf32-i386", "elf32-i386", "elf32-i386")
ENTRY(_start)

OUTPUT_ARCH(i386)

/* Loaded at physical 0x100000, linked in the direct map (virt = phys + 0xC0000000) */
SECTIONS
{
    . = 0xC0100000;
    __kernel_start = .;
    /* Stage 2 jumps to 0xC0100000, so _start has to come first */
    .text : {
        *(.text.entry)
        *(.text .text.*)
    }
    __text_end = .;
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    .bss : {
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        __bss_end = .;
    }
    __kernel_end = .;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
