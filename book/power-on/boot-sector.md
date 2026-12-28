# From the BIOS to the boot sector

When a PC is turned on the processor behaves like one of 1978: 16-bit registers, addresses of 20 bits, no protection. The BIOS, a program in the ROM of the board, checks the hardware, looks for a disk to start from, reads **one sector** of it to address `0x7C00` and jumps there. A sector is 512 bytes, and its last two must be `0x55 0xAA`. Everything else is up to those 512 bytes.

A kernel of 270 KiB doesn't fit. So starting is a relay: each program is just large enough to load the next one.

<Diagram name="disk" />

## The first sector

The first sector of a partitioned disk is the *Master Boot Record*. It holds a little code and, at a fixed position near its end, the partition table. By convention it loads the boot sector of a partition to the same address where it is itself, `0x7C00`. So the first thing it does is to get out of the way:

```asm [init/mbr/mbr.s]
copy_loop:
    movw    $0x0100, %cx
    movw    $0x7c00, %si
    movw    $0x0600, %di
    rep movsw
    
    ljmp $0, $read_PT1
```

256 words from `0x7C00` to `0x0600`, then a jump into the copy. From there it asks the BIOS for sector 1 with `int $0x13`. In this mode the BIOS is the only driver there is: the program puts a function number and its arguments in the registers and raises a software interrupt.

## The loader

Sector 1 has more to do. It reads two things: *stage 2*, a small C program, and the kernel.

```asm [init/init.s]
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
```

Where are they on the disk? The numbers come from the build. `layout.mk` measures the files that were just compiled and passes the positions to the assembler as symbols, so there is no table to keep up to date by hand: a bigger kernel moves what comes after it.

```make [layout.mk]
STAGE2_LBA      = 2
STAGE2_SECTORS  = $(call sectors_of,$(STAGE2_BIN))
KERNEL_LBA      = $(shell echo $$(( $(STAGE2_LBA) + $(STAGE2_SECTORS) )))
KERNEL_SECTORS  = $(call sectors_of,$(KERNEL_BIN))
ROOT_LBA        = $(shell echo $$(( $(KERNEL_LBA) + $(KERNEL_SECTORS) )))
```

That is also why the root partition isn't at a nice round position.

Before leaving, the loader asks the BIOS for two more things that only the BIOS can give: the *memory map*, the list of which addresses are RAM and which are taken, and the *A20 line*. The second is an old story: to stay compatible with programs of 1981, PCs can start with bit 20 of every address stuck at zero, so that the second megabyte looks like the first. A kernel that is copied to 1 MiB would end up on top of the interrupt table.

## The limit of 20 bits

An address in this mode is made of two 16-bit numbers, a *segment* and an *offset*: `segment × 16 + offset`. The most that can be reached is about 1 MiB, and the top 384 KiB of it belong to the video memory and the BIOS. The kernel wants to live at 1 MiB, where the free memory begins, but the BIOS can't write there.

The kernel is therefore loaded low, from `0xF000` up to at most `0x9FC00`, and moved up later. That window is 1158 sectors, 579 KiB: the makefile stops if the kernel ever outgrows it. A single read must not cross a segment of 64 KiB either, so `read_sector` splits the work into pieces.

This limit is a choice. Loaders such as GRUB switch back and forth between the two modes and copy a piece at a time. Butos uses half of the window today, and the simpler way is enough.

## Try it

The partition table is at byte 446 of the disk: two entries of 16 bytes. Inside butos, as root:

```sh
od -A d -t x1 -j 446 -N 32 /dev/hda
cat /proc/partitions
```

In each row the fifth byte is the type (`83` is a Linux file system) and the last eight are the first sector and the length, lowest byte first. Compare the second row with `hda2`. If you started from a USB stick, the disk is `sda`.

## Sources

`init/mbr/mbr.s`, `init/init.s`, `init/include/macro.s`, `layout.mk`
