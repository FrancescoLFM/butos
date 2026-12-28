.code16

.equ    screen_size, 0x1950
.equ    last_column, 0x4f

.equ    set_cursor, 0x02
.equ    teletype, 0x0E

.equ    video_int, 0x10
.equ    disk_int, 0x13
.equ    kb_int, 0x16

# Sector offsets/counts come from layout.mk via --defsym
.equ    bootloader_start, 0x07E00
.equ    bootloader_size, STAGE2_SECTORS
.equ    bootloader_lba, STAGE2_LBA

# Entries of 24 bytes, and where they end (also in src/mm/memmap.c)
.equ    memory_map_used, 0x0FFC
.equ    memory_map, 0x1000
.equ    memory_map_end, 0x1000 + 128 * 24

.equ    kernel_start, 0xf000
.equ    kernel_lba, KERNEL_LBA
.equ    kernel_relocated_mem, 0x100000

.macro start_f
    push    %bp
    mov     %sp, %bp
.endm

# leave is equivalent to:
#    mov     %bp, %sp
#    pop     %bp

.macro end_f
    leave
    ret
.endm

