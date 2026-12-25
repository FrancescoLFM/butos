# Kernel entry point: stage 2 jumps here (0xC0100000, start of .text) with
# paging on and the first 16 MiB identity and direct mapped.

    .code32
    .section .text.entry, "ax"
    .global _start
_start:
    cli
    # The loader doesn't clear .bss (the boot stack lives there too)
    mov     $__bss_start, %edi
    mov     $__bss_end, %ecx
    sub     %edi, %ecx
    xor     %eax, %eax
    cld
    rep stosb

    mov     $boot_stack_top, %esp
    xor     %ebp, %ebp
    call    kmain
1:
    hlt
    jmp     1b

    .section .bss
    .align  16
    .global boot_stack
boot_stack:
    .skip   16384
    .global boot_stack_top
boot_stack_top:
