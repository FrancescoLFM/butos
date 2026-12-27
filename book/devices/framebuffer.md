# The frame buffer

At power on a PC has a text screen: 80 columns, 25 rows, two bytes for each cell, and the video card draws the letters. For windows and images we need the pixels.

A *frame buffer* is a piece of memory where each pixel is a number, its color. Write there and the point lights up. All graphics, whatever libraries are on top, ends like this:

```c [src/drivers/video/fbcon.c]
        for (int i = 0; i < GLYPH_W; i++, bits <<= 1)
            out[i] = (bits & 0x80) ? fg : bg;
```

This is a row of a letter, eight pixels. The letter is a small bitmap taken from the ROM of the video card, the same ones that it uses in text mode.

## Finding the card

Setting the resolution is the hard part, because every manufacturer does it its own way. Butos has two drivers behind one interface:

- `bga.c`, for the virtual card of QEMU, Bochs and VirtualBox. It has a few registers: width, height, depth, on. Any size will do;
- `vbe.c`, for all the others, through the BIOS.

The second one deserves a story. The BIOS of every video card can change resolution, with an interface called VESA. But the BIOS is 16-bit code, and the kernel [left that world](../power-on/higher-half) at boot. So it goes back: it turns off interrupts and paging, returns to real mode, executes one `int 0x10`, and does everything again in the opposite direction. While this happens there is no memory protection, no kernel, nothing. It is done only to read the list of modes and to set one.

It's slow and inelegant, and it lets butos show graphics on cards that it knows nothing about.

## Writing fast

Device memory isn't like the rest: the processor must not keep a copy in its cache, or the screen wouldn't change. But writing pixels one by one without a cache is very slow.

There is a type of memory in between, *write-combining*: writes are gathered in a small buffer and go out in blocks of 64 bytes. The kernel asks for it with a bit in the page table, after setting up a processor register called PAT. Reading, instead, remains slow. The rule for those who draw is: compose elsewhere, then copy in order, and never read from the screen.

## Given to programs

`/dev/fb0` speaks the language of Linux: `ioctl` to know width, height and format of the pixels, and `mmap` to have the memory. The [region](../memory/address-spaces) that results is of a special kind: its pages aren't RAM, nobody must count them or free them.

A program that draws must first ask the console to stop, with `KDSETMODE`. Two would be drawing on the same screen. If that program crashes, who gives the screen back? The kernel does, when the last descriptor of `/dev/fb0` is closed. A panic does it as well, otherwise the message would be printed where nobody can see it.

## Changing while running

`fbset 1280x800` changes the resolution of a running system. The console gets a new grid, and the program in the foreground receives a signal, `SIGWINCH`: "the window has another size". It is the same thing that happens when you resize a terminal window, and the same programs know what to do.

## Limits

No acceleration: every pixel is computed by the processor. No waiting for the vertical retrace, so a fast animation can show a tear. One card at a time.

## Try it

```sh
fbset -l                    # the modes
fbset 800x600; stty size
fbset 1024x768
fbset -t                    # test card
head -c 200000 /dev/urandom > /dev/fb0; clear
```

The last line writes random numbers on the first rows of the screen. Everything is a file, after all.

## Sources

`src/drivers/video/fb.c`, `src/drivers/video/bga.c`, `src/drivers/video/vbe.c`, `src/drivers/video/fbcon.c`, `src/arch/bios.c`, `doc/video.md`
