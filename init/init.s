    .code16
    .text
    .include    "include/macro.s"

    .global init
init:
    cld
    xor     %ax, %ax
    mov     %ax, %ds
    mov     %ax, %es
    mov     %ax, %ss
    mov     %ax, %gs
    mov     %ax, %fs

    mov     $0x7000, %bp
    mov     %bp, %sp

    ljmp    $0, $_start
_start:
    # Reading the kernel bootloader from the disk
    movb    %dl, (drive_number)
    mov     $bootloader_lba, %cx
    mov     $bootloader_size, %ax
    mov     $bootloader_start, %bx
    call    read_sector
    # Reading the kernel from the disk
    mov     $kernel_lba, %cx
    mov     (num_sectors), %ax
    mov     $kernel_start, %bx
    call    read_sector

    # The memory map, which only the BIOS knows (src/mm/memmap.c)
    mov     $memory_map, %di
    xor     %ebx, %ebx
1:
    mov     $0xE820, %eax
    mov     $24, %ecx
    mov     $0x534D4150, %edx
    int     $0x15
    jc      2f
    cmp     $0x534D4150, %eax
    jne     2f
    add     $24, %di
    cmp     $memory_map_end, %di
    jae     2f
    test    %ebx, %ebx
    jnz     1b
2:
    mov     %di, (memory_map_used)

    # Line 20 of the addresses, which old PCs start without: by the BIOS, then by the chipset
    mov     $0x2401, %ax
    int     $0x15
    in      $0x92, %al
    test    $0x02, %al
    jnz     3f
    or      $0x02, %al
    and     $0xFE, %al
    out     %al, $0x92
3:

    cli
    lgdt    gdt_descriptor

    # Let's go in 32 bits protected mode
    mov     %cr0, %eax
    or      $0x01, %al
    mov     %eax, %cr0

    ljmp    $0x08, $init_protected
    
    .code32
init_protected:
    # Initializing register for the protected mode
    # (before the copy: the real mode segments have a 64K limit)
    mov     $0x10, %ax
    mov     %ax, %ds
    mov     %ax, %es
    mov     %ax, %fs
    mov     %ax, %gs
    mov     %ax, %ss

    # Copying SEC sectors (512 bytes = 0x80 longs each) of kernel
    movl    $(0x80 * SEC), %ecx
    movl    $kernel_start, %esi
    movl    $kernel_relocated_mem, %edi
    rep movsl

    xor     %eax, %eax
    mov     %eax, %ebx
    mov     %eax, %ecx
    mov     %eax, %edx
    jmp     bootloader_start
    .data

    .global drive_number
drive_number:
    .byte   0x00

num_sectors:
    .word   SEC
