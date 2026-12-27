# Video

`/dev/fb0` is the frame buffer of the video card, with the requests and
structures of the Linux `<linux/fb.h>` (`<butos/fb.h>`). The console is drawn on
it. Without a usable card there is no `/dev/fb0` and the console stays on the VGA
text screen, 80x25.

## Drivers (`src/drivers/video/`)

| file     | cards                                                       | modes |
|----------|-------------------------------------------------------------|-------|
| `bga.c`  | QEMU `-vga std` and `bochs-display`, VirtualBox VBoxVGA     | any size up to the video memory, panning |
| `vbe.c`  | any card whose BIOS has VESA VBE 2.0 (tried in QEMU: cirrus, vmware, virtio, ati) | those the BIOS lists |
| `fb.c`   | current mode, `/dev/fb0`, choice of the mode at boot        | |
| `fbcon.c`| the console on a frame buffer                               | |

A driver is a probe function called by `video_init` and a `struct fb_ops`. Only the
first card found is used; pixels are always 15, 16, 24 or 32 bit direct color.

`vbe.c` calls the BIOS with `bios_int` (`arch/bios.c`, `arch/realmode.s`): the CPU
leaves paging and protected mode for one `int 0x10` and comes back, with interrupts
disabled. It is only done to list and to set modes. The font of the console (8x16,
CP437) is also asked to the BIOS, whatever the driver.

## Choosing the mode

* At boot: `make -C src clean && make VIDEO=1280x800` (or `1280x800x16`; default
  `1024x768`). If the card doesn't have it, the largest one that isn't larger.
  `VIDEO=text` never leaves the VGA text screen.
* Running: `fbset` (current mode), `fbset -l` (list), `fbset 800x600`, `fbset -t`
  (test card). The console follows: new size, SIGWINCH to the foreground group.
* Card of the virtual machine: `make run VGA=cirrus`; also for the tests, `VGA=cirrus make test`.

The serial line mirrors the console, whose size is that of the screen: for full-screen
programs over serial set the size of the other terminal, or `stty rows 24 cols 80`.

## Programs that draw

1. `open("/dev/fb0", O_RDWR)`: root and group `video`.
2. `ioctl(tty, KDSETMODE, KD_GRAPHICS)` on the console, which stops drawing.
3. `mmap(MAP_SHARED)` the memory: `line_length` bytes per line. Mappings are
   write-combining: write in order, avoid reading back.
4. `KDSETMODE` with `KD_TEXT` at the end. It also happens when the last descriptor of
   `/dev/fb0` is closed, so a crash doesn't leave the console dead, and in a kernel panic.

Not there: acceleration, hardware cursor, waiting for the vertical retrace, `FBIOBLANK`
(ENOTTY), more than one card, cards behind a PCI bridge.
