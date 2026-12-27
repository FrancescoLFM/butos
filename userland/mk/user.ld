/*
 * Linker script for butos user programs: static ELF32 at 0x08048000.
 * Two PT_LOAD segments: read-only (text + rodata) and read-write
 * (data + bss), each starting on its own page.
 */

OUTPUT_FORMAT("elf32-i386")
OUTPUT_ARCH(i386)
ENTRY(_start)

PHDRS
{
    text PT_LOAD FILEHDR PHDRS FLAGS(5);    /* R X */
    data PT_LOAD FLAGS(6);                  /* R W */
    tls PT_TLS FLAGS(4);                    /* initial values of the __thread variables */
}

SECTIONS
{
    . = 0x08048000 + SIZEOF_HEADERS;

    .init : { KEEP(*(SORT_NONE(.init))) } :text
    .text : {
        *(.text.unlikely .text.unlikely.*)
        *(.text.startup .text.startup.*)
        *(.text .text.* .gnu.linkonce.t.*)
    } :text
    .fini : { KEEP(*(SORT_NONE(.fini))) } :text

    .rodata : { *(.rodata .rodata.* .gnu.linkonce.r.*) } :text
    .eh_frame_hdr : { *(.eh_frame_hdr) } :text
    .eh_frame : { KEEP(*(.eh_frame)) } :text

    . = ALIGN(0x1000);

    .tdata : { *(.tdata .tdata.* .gnu.linkonce.td.*) } :data :tls
    .tbss : { *(.tbss .tbss.* .gnu.linkonce.tb.*) *(.tcommon) } :data :tls

    .preinit_array : {
        PROVIDE_HIDDEN(__preinit_array_start = .);
        KEEP(*(.preinit_array))
        PROVIDE_HIDDEN(__preinit_array_end = .);
    } :data
    .init_array : {
        PROVIDE_HIDDEN(__init_array_start = .);
        KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.ctors.*)))
        KEEP(*(.init_array .ctors))
        PROVIDE_HIDDEN(__init_array_end = .);
    } :data
    .fini_array : {
        PROVIDE_HIDDEN(__fini_array_start = .);
        KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*) SORT_BY_INIT_PRIORITY(.dtors.*)))
        KEEP(*(.fini_array .dtors))
        PROVIDE_HIDDEN(__fini_array_end = .);
    } :data

    .got : { *(.got .got.plt) } :data
    .data : { *(.data .data.* .gnu.linkonce.d.*) } :data

    .bss : {
        __bss_start = .;
        *(.dynbss)
        *(.bss .bss.* .gnu.linkonce.b.*)
        *(COMMON)
        . = ALIGN(4);
    } :data
    _end = .;
    PROVIDE(end = .);

    /* debug sections stay non-allocated */
    .comment 0 : { *(.comment) }
    .debug          0 : { *(.debug) }
    .debug_info     0 : { *(.debug_info .gnu.linkonce.wi.*) }
    .debug_abbrev   0 : { *(.debug_abbrev) }
    .debug_line     0 : { *(.debug_line .debug_line.* .debug_line_end) }
    .debug_frame    0 : { *(.debug_frame) }
    .debug_str      0 : { *(.debug_str) }
    .debug_loc      0 : { *(.debug_loc) }
    .debug_aranges  0 : { *(.debug_aranges) }
    .debug_ranges   0 : { *(.debug_ranges) }
    .debug_line_str 0 : { *(.debug_line_str) }
    .debug_loclists 0 : { *(.debug_loclists) }
    .debug_rnglists 0 : { *(.debug_rnglists) }
    .debug_addr     0 : { *(.debug_addr) }
    .debug_str_offsets 0 : { *(.debug_str_offsets) }

    /DISCARD/ : { *(.note.GNU-stack) *(.gnu_debuglink) *(.gnu.lto_*) *(.note.gnu.build-id) *(.interp) *(.dynamic) *(.dynsym) *(.dynstr) *(.hash) *(.gnu.hash) *(.rel.*) }
}
