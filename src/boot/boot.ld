OUTPUT_FORMAT("elf32-i386", "elf32-i386", "elf32-i386")
ENTRY(_start)

OUTPUT_ARCH(i386)

MEMORY
{
    RAM (rwx) : ORIGIN = 0x07E00, LENGTH = 28K
}

SECTIONS
{
    . = 0x07E00;
    .text : { *(.text .text.*) } > RAM
    .rodata : { *(.rodata .rodata.*) } > RAM
    .data : { *(.data .data.*) } > RAM
    .bss : { *(.bss .bss.* COMMON) } > RAM
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
