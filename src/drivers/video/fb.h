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
 *   nv50.c   not a driver of its own: the 2D engine of some NVIDIA cards, for fb_fill and fb_copy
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

/* What goes to the monitor */
struct fb_timing {
    uint32_t khz;                   /* pixels per millisecond */
    uint32_t xres, yres;            /* 0: not known */
    uint32_t xtotal, ytotal;        /* with the blanking */
};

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

/*
 * A card that draws by itself. Functions return 0, when the pixels are there, or -errno: then the
 * card is not used anymore, and the processor draws. Interrupts are off.
 */
struct fb_accel {
    const char *name;
    /* After every change of mode; stop before it, because the BIOS knows nothing of this */
    int (*start)(struct fb *fb);
    void (*stop)(struct fb *fb);
    /* Rectangles inside the memory of the mode, color is a pixel */
    int (*fill)(struct fb *fb, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
    /* They may overlap */
    int (*copy)(struct fb *fb, uint32_t sx, uint32_t sy, uint32_t dx, uint32_t dy, uint32_t w, uint32_t h);
    /* From the shadow to the screen, only if start has set uploads. Doesn't wait for the end, the
       other operations and stop do */
    int (*upload)(struct fb *fb, const struct fb_rect *rects, size_t n);
    /* The current timings, also when it isn't started. A flat panel has always its own, whatever
       the mode. -errno if they make no sense */
    int (*timing)(struct fb *fb, struct fb_timing *t);
};

struct fb {
    const char *name;
    const struct fb_ops *ops;
    const struct fb_accel *accel;   /* NULL: only the processor draws */
    int accel_on;
    struct fb_timing panel;         /* the native ones of the monitor */
    int accel_tested;               /* on a real card: may be started at every boot */
    int uploads;
    /* The screen in ordinary memory, for programs (FB_SHADOW_OFFSET): same layout. NULL until a
       card that can read it is started, then there forever, because it may be mapped */
    uint8_t *shadow;
    size_t shadow_size;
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

/* Rectangles inside the memory of the mode, drawn by the card or else by the processor (whose
   copies are slow: it has to read back from the card) */
void fb_fill(struct fb *fb, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);
void fb_copy(struct fb *fb, uint32_t sx, uint32_t sy, uint32_t dx, uint32_t dy, uint32_t w, uint32_t h);

/* From the shadow to the screen */
void fb_upload(struct fb *fb, const struct fb_rect *rects, size_t n);

/* Channels of 16 (5-6-5), 15, 24 and 32 bits per pixel, blue lowest */
void fb_set_channels(struct fb_mode *m);

/* The preferred timings of a monitor from block 0 of its EDID, -EINVAL (and t as it was) if it makes
   no sense */
#define FB_EDID_SIZE    128
int fb_parse_edid(const uint8_t *edid, struct fb_timing *t);

/* Drivers: whether they found their card, filling fb but for mode */
int bochs_probe(struct fb *fb);
int vbe_probe(struct fb *fb);
/* Sets accel if the card is one of its own, and nothing else */
void nv50_probe(struct fb *fb);

#endif
