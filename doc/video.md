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
| `nv50.c` | not a video driver: the 2D engine of NVIDIA cards from G84 to GT21x, see below | those of `vbe.c` |
| `nv50_ctx.c` | tables for it, from the Linux driver nouveau (MIT license) | |
| `fb.c`   | current mode, `/dev/fb0`, choice of the mode at boot        | |
| `fbcon.c`| the console on a frame buffer                               | |

A driver is a probe function called by `video_init` and a `struct fb_ops`. Only the
first card found is used; pixels are always 15, 16, 24 or 32 bit direct color.

`vbe.c` calls the BIOS with `bios_int` (`arch/bios.c`, `arch/realmode.s`): the CPU
leaves paging and protected mode for one `int 0x10` and comes back, with interrupts
disabled. It is only done to list and to set modes. The font of the console (8x16,
CP437) is also asked to the BIOS, whatever the driver.

## Choosing the mode

* At boot: that of the monitor, if it is known: from its EDID, which `vbe.c` asks the BIOS for
  and `bga.c` finds in the registers of the card, or from the timings that an NVIDIA card is
  sending to it (`nv50.c`). If the BIOS has no such mode, the largest of the same shape, and `dmesg`
  lists those there are. Else `1024x768`.
* In QEMU the monitor is 1280x800, or `make run RES=1920x1080` (only with `-vga std`).
  `make run FULL=1` opens it full screen, at the resolution of the host's screen.
* Always the same at boot: `make -C src clean && make VIDEO=1280x800` (or `1280x800x16`). If the
  card doesn't have it, the largest one that isn't larger. `VIDEO=text` never leaves the VGA text
  screen.
* Running: `fbset` (current mode), `fbset -l` (list), `fbset 800x600`, `fbset -t`
  (test card). The console follows: new size, SIGWINCH to the foreground group.
* The refresh rate is that of the BIOS: `fbset` shows it if it is known (`pixclock` and margins
  of `FBIOGET_VSCREENINFO`), and so does the X server. It can't be changed; the panel of a laptop has only
  one anyway.
* Card of the virtual machine: `make run VGA=cirrus`; also for the tests, `VGA=cirrus make test`.

The serial line mirrors the console, whose size is that of the screen: for full-screen
programs over serial set the size of the other terminal, or `stty rows 24 cols 80`.

## Cards that draw by themselves

There is no standard way to use a graphics processor: each family wants its own driver. The
modes stay with the BIOS, a `struct fb_accel` (`fb.h`) only adds two operations, filling and
copying rectangles. The console scrolls with them, and programs have `FBIO_FILLRECT` and
`FBIO_COPYAREA`, which the processor does when the card can't.

A card that gets stuck may take the machine with it, so `/etc/rc` only turns on those the driver
has already worked on (`fbset -a auto`, `accel_tested` in `struct fb`): chip A5. By hand, as root:

    fbset -a off
    fbset -a test       # the processor: wrong pixels and speed
    fbset -a on         # starts the engine; if it fails, dmesg has its registers
    fbset -a test       # the card

After an error while drawing the processor takes over.

### The shadow

Copies inside the screen matter to the console, not to the X server, which draws in ordinary
memory: reading the screen back is too slow for scrolling and translucency. There the
time goes in copying to the card what has changed. So a card can also have `upload`: the
kernel keeps a copy of the screen in memory, the shadow, which programs map at
`FB_SHADOW_OFFSET` of `/dev/fb0` and draw in, and `FBIO_UPLOAD` tells the card which rectangles
to fetch. It does it by itself, while the program goes on. If a pixel changes before
the card has read it, nothing is lost: whoever changed it asks for another upload.

The card can reach the shadow and nothing else of the memory, and only to read it (unless it
refuses to, then the driver tries with writable pages: `dmesg` tells). Without such a
card there is no shadow (`ENODEV`), and programs copy as before.

`nv50.c` is for the GeForce 8 to 300 and the Quadros of those years (chips 84 to A8, not those
in the chipset), and needs 128 MiB of video memory and 15, 16 or 32 bits per pixel. It was written
for the Quadro FX 880M (GT216, chip A5) of the ThinkPad W510, the only card it has run on: no wrong
pixels, and at 1024x768 with 32 bits it fills 2052 and copies 812 million pixels per second (the
processor 526 and 1: it has to read the screen back). QEMU
emulates none of these cards. `lspci` tells which card a computer has.

On the W510 the card fetches 1289 million pixels per second, and the processor would copy 529. When
the card starts, uploads have a test of their own, and if it fails the rest works without them.

## Programs that draw

1. `open("/dev/fb0", O_RDWR)`: root and group `video`.
2. `ioctl(tty, KDSETMODE, KD_GRAPHICS)` on the console, which stops drawing.
3. `mmap(MAP_SHARED)` the memory: `line_length` bytes per line. Mappings are
   write-combining: write in order, avoid reading back.
4. `KDSETMODE` with `KD_TEXT` at the end. It also happens when the last descriptor of
   `/dev/fb0` is closed, so a crash doesn't leave the console dead, and in a kernel panic.

Not there: 3D, hardware cursor, waiting for the vertical retrace, `FBIOBLANK`
(ENOTTY), more than one card, cards behind a PCI bridge.
