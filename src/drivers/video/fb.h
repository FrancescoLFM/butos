#ifndef DRIVERS_VIDEO_FB_H
#define DRIVERS_VIDEO_FB_H

#include <include/def.h>
#include <fs/file.h>
#include <butos/fb.h>

/*
 * Frame buffers. A driver finds a card, says which modes it has and sets
 * them; this layer owns the current mode, /dev/fb0 and the choice of the
 * mode at boot, and the console (drivers/video/fbcon.c) draws on the memory.
 *
 * Drivers, in the order they are tried:
 *   bga.c    "DISPI" interface of QEMU's std VGA, bochs-display and VirtualBox
 *   vbe.c    any card whose BIOS has VESA VBE 2.0, by calling the BIOS
 * Only the first card found is used. Without one the console stays on the VGA
 * text screen and there is no /dev/fb0.
 */

/* Most video memory that is mapped */
#define FB_MAX_MEMORY   (64u * 1024 * 1024)

/* A video mode with direct color pixels in a linear frame buffer */
struct fb_mode {
    uint32_t xres, yres, bpp;       /* what identifies it; bpp: 15, 16, 24 or 32 */
    uint32_t pitch;                 /* bytes per line */
    uint32_t yres_virtual;          /* lines that can be shown by panning, at least yres */
    struct fb_bitfield red, green, blue, transp;
};

struct fb;

struct fb_ops {
    /* The index-th mode (complete), -EINVAL past the last one */
    int (*get_mode)(struct fb *fb, uint32_t index, struct fb_mode *m);
    /* Completes m given xres, yres and bpp (0: the deepest available), -EINVAL if it can't be set */
    int (*find_mode)(struct fb *fb, struct fb_mode *m);
    /* Sets a mode from find_mode */
    int (*set_mode)(struct fb *fb, const struct fb_mode *m);
    /* First line shown; NULL: always 0 */
    int (*pan)(struct fb *fb, uint32_t yoffset);
};

struct fb {
    const char *name;
    const struct fb_ops *ops;
    uintptr_t phys;                 /* page aligned */
    size_t size;                    /* bytes mapped, whole pages */
    volatile uint8_t *mem;
    struct fb_mode mode;            /* the current one, xres is 0 before the first */
    uint32_t yoffset;
};

/* Looks for a card, sets the boot mode and moves the console there. After kheap_init
   and before the first process */
void video_init(void);
/* The frame buffer, NULL if there is none */
struct fb *fb_device(void);
/* devfs open hook of /dev/fb0 */
int fb_open(struct file *f);

/* Channels of 16 (5-6-5), 15, 24 and 32 bits per pixel, blue lowest */
void fb_set_channels(struct fb_mode *m);

/* Drivers: whether they found their card, filling fb but for mode */
int bochs_probe(struct fb *fb);
int vbe_probe(struct fb *fb);

#endif
