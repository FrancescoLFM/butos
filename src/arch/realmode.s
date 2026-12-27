# Trip to real mode and back, for one BIOS interrupt (arch/bios.c).
#
# bios_stub is copied to physical 0x8000, where it runs with the first 4 MiB
# identity mapped, then without paging, then in real mode with every segment 0:
# its addresses are the same all along.

    .set    STUB, 0x8000

    .text
    .code32
# void bios_enter(void): interrupts disabled, page directory with the identity mapping loaded
    .global bios_enter
bios_enter:
    pushal
    mov     $STUB, %eax
    call    *%eax
    popal
    ret

    .section .rodata
    .global bios_stub, bios_stub_end, bios_stub_regs, bios_stub_vector

    .align  16
bios_stub:
    mov     %esp, (save_esp - bios_stub + STUB)
    mov     %cr0, %eax
    mov     %eax, (save_cr0 - bios_stub + STUB)
    mov     %cr3, %eax
    mov     %eax, (save_cr3 - bios_stub + STUB)
    mov     %cr4, %eax
    mov     %eax, (save_cr4 - bios_stub + STUB)
    sgdt    (save_gdt - bios_stub + STUB)
    sidt    (save_idt - bios_stub + STUB)

    # Paging off; clearing CR4.PGE also drops the global pages from the TLB
    mov     %cr0, %eax
    and     $0x7FFFFFFF, %eax
    mov     %eax, %cr0
    xor     %eax, %eax
    mov     %eax, %cr4
    mov     %eax, %cr3

    lgdt    (stub_gdt_ptr - bios_stub + STUB)
    lidt    (real_idt_ptr - bios_stub + STUB)
    ljmp    $0x08, $(1f - bios_stub + STUB)

    .code16
1:  # 16-bit protected mode, for the 64 KiB segment limits of real mode
    mov     $0x10, %ax
    mov     %ax, %ds
    mov     %ax, %es
    mov     %ax, %fs
    mov     %ax, %gs
    mov     %ax, %ss
    mov     %cr0, %eax
    and     $0xFFFFFFFE, %eax
    mov     %eax, %cr0
    ljmp    $0, $(1f - bios_stub + STUB)

1:  # Real mode
    xor     %ax, %ax
    mov     %ax, %ds
    mov     %ax, %fs
    mov     %ax, %gs
    mov     %ax, %ss
    mov     $STUB, %sp
    cld
    movw    (reg_es - bios_stub + STUB), %es
    movl    (reg_eax - bios_stub + STUB), %eax
    movl    (reg_ebx - bios_stub + STUB), %ebx
    movl    (reg_ecx - bios_stub + STUB), %ecx
    movl    (reg_edx - bios_stub + STUB), %edx
    movl    (reg_esi - bios_stub + STUB), %esi
    movl    (reg_edi - bios_stub + STUB), %edi
    movl    (reg_ebp - bios_stub + STUB), %ebp
    movw    (reg_ds - bios_stub + STUB), %ds

    .byte   0xCD                            # int
bios_stub_vector:
    .byte   0

    cli
    pushfl
    pushw   %ds
    pushw   $0
    popw    %ds
    popw    (reg_ds - bios_stub + STUB)
    popl    (reg_eflags - bios_stub + STUB)
    movl    %eax, (reg_eax - bios_stub + STUB)
    movl    %ebx, (reg_ebx - bios_stub + STUB)
    movl    %ecx, (reg_ecx - bios_stub + STUB)
    movl    %edx, (reg_edx - bios_stub + STUB)
    movl    %esi, (reg_esi - bios_stub + STUB)
    movl    %edi, (reg_edi - bios_stub + STUB)
    movl    %ebp, (reg_ebp - bios_stub + STUB)
    movw    %es, (reg_es - bios_stub + STUB)

    # The BIOS may have loaded its own tables
    lgdtl   (stub_gdt_ptr - bios_stub + STUB)
    mov     %cr0, %eax
    or      $1, %eax
    mov     %eax, %cr0
    ljmpl   $0x18, $(1f - bios_stub + STUB)

    .code32
1:
    mov     $0x20, %ax
    mov     %ax, %ds
    mov     %ax, %es
    mov     %ax, %ss
    mov     (save_cr4 - bios_stub + STUB), %eax
    mov     %eax, %cr4
    mov     (save_cr3 - bios_stub + STUB), %eax
    mov     %eax, %cr3
    mov     (save_cr0 - bios_stub + STUB), %eax
    mov     %eax, %cr0
    jmp     1f
1:
    # The tables of the kernel are at virtual addresses: only now they can be used
    lgdt    (save_gdt - bios_stub + STUB)
    lidt    (save_idt - bios_stub + STUB)
    mov     $0x10, %ax
    mov     %ax, %ds
    mov     %ax, %es
    mov     %ax, %fs
    mov     %ax, %gs
    mov     %ax, %ss
    mov     (save_esp - bios_stub + STUB), %esp
    ljmp    $0x08, $(1f - bios_stub + STUB)
1:
    ret

    .align  8
stub_gdt:
    .quad   0
    .quad   0x00009A000000FFFF              # 0x08 16-bit code, base 0, limit 64 KiB
    .quad   0x000092000000FFFF              # 0x10 16-bit data
    .quad   0x00CF9A000000FFFF              # 0x18 flat 32-bit code
    .quad   0x00CF92000000FFFF              # 0x20 flat 32-bit data
stub_gdt_ptr:
    .word   stub_gdt_ptr - stub_gdt - 1
    .long   stub_gdt - bios_stub + STUB
real_idt_ptr:
    .word   0x3FF
    .long   0
save_gdt:
    .skip   6
save_idt:
    .skip   6
    .align  4
save_esp:
    .long   0
save_cr0:
    .long   0
save_cr3:
    .long   0
save_cr4:
    .long   0
# struct bios_regs
bios_stub_regs:
reg_eax:
    .long   0
reg_ebx:
    .long   0
reg_ecx:
    .long   0
reg_edx:
    .long   0
reg_esi:
    .long   0
reg_edi:
    .long   0
reg_ebp:
    .long   0
reg_ds:
    .word   0
reg_es:
    .word   0
reg_eflags:
    .long   0
bios_stub_end:
