#ifndef _BUTOS_FB_H
#define _BUTOS_FB_H

/*
 * Frame buffer devices (/dev/fb0): requests and structures are those of the
 * Linux <linux/fb.h>, so that programs written for it only need a recompile.
 * The pixels are reached with mmap(MAP_SHARED), read, write and lseek.
 */

#define FBIOGET_VSCREENINFO 0x4600  /* struct fb_var_screeninfo * */
#define FBIOPUT_VSCREENINFO 0x4601  /* changes mode; updated with what was set */
#define FBIOGET_FSCREENINFO 0x4602  /* struct fb_fix_screeninfo * */
#define FBIOPAN_DISPLAY     0x4606  /* const struct fb_var_screeninfo *: xoffset, yoffset */
#define FBIOBLANK           0x4611  /* int FB_BLANK_* */
/* Butos: the modes of the card. index is given, the rest returned; EINVAL past the last one */
#define FBIO_GETMODE        0x46F0  /* struct fb_modeinfo * */

/* Color maps: ENOTTY, colors are always direct */
#define FBIOGETCMAP             0x4604  /* struct fb_cmap * */
#define FBIOPUTCMAP             0x4605

/* Those butos doesn't use are here for programs that handle them all */
#define FB_TYPE_PACKED_PIXELS       0
#define FB_TYPE_PLANES              1
#define FB_TYPE_INTERLEAVED_PLANES  2
#define FB_TYPE_TEXT                3
#define FB_TYPE_VGA_PLANES          4
#define FB_VISUAL_MONO01            0
#define FB_VISUAL_MONO10            1
#define FB_VISUAL_TRUECOLOR         2
#define FB_VISUAL_PSEUDOCOLOR       3
#define FB_VISUAL_DIRECTCOLOR       4
#define FB_VISUAL_STATIC_PSEUDOCOLOR 5
#define FB_SYNC_HOR_HIGH_ACT        1
#define FB_SYNC_VERT_HIGH_ACT       2

#define FB_ACTIVATE_NOW     0
#define FB_ACTIVATE_TEST    2       /* only check whether the mode can be set */
#define FB_ACTIVATE_MASK    15
#define FB_CHANGE_CMAP_VBL  32

#define FB_BLANK_UNBLANK    0
#define FB_BLANK_POWERDOWN  4

struct fb_fix_screeninfo {
    char id[16];                    /* driver */
    unsigned long smem_start;       /* physical address */
    unsigned int smem_len;          /* bytes that can be mapped */
    unsigned int type;
    unsigned int type_aux;
    unsigned int visual;
    unsigned short xpanstep;        /* 0: can't pan */
    unsigned short ypanstep;
    unsigned short ywrapstep;
    unsigned int line_length;       /* bytes from a line to the next */
    unsigned long mmio_start;
    unsigned int mmio_len;
    unsigned int accel;
    unsigned short capabilities;
    unsigned short reserved[2];
};

struct fb_bitfield {
    unsigned int offset;            /* of the lowest bit */
    unsigned int length;
    unsigned int msb_right;
};

struct fb_var_screeninfo {
    unsigned int xres;
    unsigned int yres;
    unsigned int xres_virtual;
    unsigned int yres_virtual;
    unsigned int xoffset;
    unsigned int yoffset;
    unsigned int bits_per_pixel;
    unsigned int grayscale;
    struct fb_bitfield red;
    struct fb_bitfield green;
    struct fb_bitfield blue;
    struct fb_bitfield transp;
    unsigned int nonstd;
    unsigned int activate;          /* FB_ACTIVATE_* */
    unsigned int height;            /* mm, unknown: 0xFFFFFFFF */
    unsigned int width;
    unsigned int accel_flags;
    unsigned int pixclock;          /* timings: not used, always 0 */
    unsigned int left_margin;
    unsigned int right_margin;
    unsigned int upper_margin;
    unsigned int lower_margin;
    unsigned int hsync_len;
    unsigned int vsync_len;
    unsigned int sync;
    unsigned int vmode;
    unsigned int rotate;
    unsigned int colorspace;
    unsigned int reserved[4];
};

struct fb_modeinfo {
    unsigned int index;
    unsigned int xres;
    unsigned int yres;
    unsigned int bits_per_pixel;
};

struct fb_cmap {
    unsigned int start;
    unsigned int len;
    unsigned short *red;
    unsigned short *green;
    unsigned short *blue;
    unsigned short *transp;
};

#endif
