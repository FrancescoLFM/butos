    # Origin = 0x0600
    .code16
    .text

    # Some BIOSes take the first sector of a USB stick for that of a floppy, and write
    # in the place of its parameters: no code there
    jmp     self_relocation
    .org    0x5A

self_relocation:
    cli
    cld
    xor     %ax, %ax
    mov     %ax, %ds
    mov     %ax, %es
    mov     %ax, %ss
    mov     $0x7c00, %sp
    mov     %ax, %gs
    mov     %ax, %fs
copy_loop:
    movw    $0x0100, %cx
    movw    $0x7c00, %si
    movw    $0x0600, %di
    rep movsw
    
    ljmp $0, $read_PT1

    # The BIOS left the number of the disk in DL: it goes on to the loader
read_PT1:
    sti
    mov     $5, %bp
1:
    mov     $0x0201, %ax
    mov     $2, %cx
    xor     %dh, %dh
    mov     $0x7c00, %bx
    int     $0x13
    jnc     3f
    xor     %ah, %ah
    int     $0x13
    dec     %bp
    jnz     1b

    mov     $message, %si
2:
    lodsb
    test    %al, %al
    jz      4f
    mov     $0x0E, %ah
    mov     $7, %bx
    int     $0x10
    jmp     2b
4:
    hlt
    jmp     4b
3:
    ljmp    $0, $0x7c00

message:
    .asciz  "Can't read the disk"

    # The kernel looks for the disk with these 72 bytes: it is the one it started from
    .data
UID:
    .long DISK_ID
RESERVED:
    .word 0
    # Only one may be active. The positions as cylinder, head and sector are not used
PT1:
    .byte 0x80          # Active partition
    .byte 0, 2, 0       # Second sector
    .byte 0xDA          # Not a filesystem
    .byte 0xFE, 0xFF, 0xFF
    .long 1
    .long ROOT_LBA - 1

PT2:
    .byte 0
    .byte 0xFE, 0xFF, 0xFF
    .byte 0x83          # ext2
    .byte 0xFE, 0xFF, 0xFF
    .long ROOT_LBA
    .long ROOT_SECTORS
