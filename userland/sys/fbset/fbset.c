/*
 * fbset - show or change the video mode of the frame buffer
 *
 *   fbset [-d device]                      the current mode
 *   fbset [-d device] -l                   the modes of the card
 *   fbset [-d device] WIDTHxHEIGHT[xBPP]   sets a mode; the console follows
 *   fbset [-d device] -t                   test card, until Enter
 */
#include <err.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <butos/fb.h>

static struct fb_var_screeninfo var;
static struct fb_fix_screeninfo fix;

static void usage(void)
{
    fprintf(stderr, "usage: fbset [-d device] [-l | -t | WIDTHxHEIGHT[xBPP]]\n");
    exit(2);
}

static void get_info(int fd)
{
    if (ioctl(fd, FBIOGET_VSCREENINFO, &var) || ioctl(fd, FBIOGET_FSCREENINFO, &fix))
        err(1, "can't read the video mode");
}

static unsigned depth(void)
{
    return var.bits_per_pixel == 16 && var.green.length == 5 ? 15 : var.bits_per_pixel;
}

static void show(const char *device)
{
    printf("%s: %s, %ux%ux%u\n", device, fix.id, var.xres, var.yres, depth());
    printf("    memory   %u KiB at 0x%08lx, %u bytes per line, %u lines\n", fix.smem_len / 1024,
           fix.smem_start, fix.line_length, var.yres_virtual);
    printf("    pixel    red %u/%u, green %u/%u, blue %u/%u (bits/offset)\n", var.red.length, var.red.offset,
           var.green.length, var.green.offset, var.blue.length, var.blue.offset);
}

static void list(int fd)
{
    struct fb_modeinfo m;

    for (m.index = 0; ioctl(fd, FBIO_GETMODE, &m) == 0; m.index++)
        printf("%ux%ux%u%s\n", m.xres, m.yres, m.bits_per_pixel,
               m.xres == var.xres && m.yres == var.yres && m.bits_per_pixel == depth() ? " *" : "");
}

static void set(int fd, const char *mode)
{
    unsigned x, y, bpp = 0;
    char extra;
    int n = sscanf(mode, "%ux%ux%u%c", &x, &y, &bpp, &extra);

    if (n != 2 && n != 3)
        usage();
    if (n == 2) {
        /* The depth there is now, or the deepest the size has */
        struct fb_modeinfo m;
        unsigned best = 0;

        for (m.index = 0; ioctl(fd, FBIO_GETMODE, &m) == 0; m.index++) {
            if (m.xres != x || m.yres != y)
                continue;
            if (m.bits_per_pixel == depth())
                best = 100;
            else if (m.bits_per_pixel > best)
                best = m.bits_per_pixel;
        }
        bpp = best == 0 || best == 100 ? depth() : best;
    }
    var.xres = var.xres_virtual = x;
    var.yres = var.yres_virtual = y;
    var.xoffset = var.yoffset = 0;
    var.bits_per_pixel = bpp == 15 ? 16 : bpp;
    var.green.length = bpp == 15 ? 5 : 6;
    var.activate = FB_ACTIVATE_NOW;
    if (ioctl(fd, FBIOPUT_VSCREENINFO, &var))
        err(1, "can't set %s", mode);
}

/* ---- test card ---- */

static unsigned char *mem;

static unsigned scale(unsigned value8, const struct fb_bitfield *f)
{
    return (f->length < 8 ? value8 >> (8 - f->length) : value8) << f->offset;
}

static void put(unsigned x, unsigned y, unsigned rgb)
{
    unsigned char *p = mem + y * fix.line_length + x * (var.bits_per_pixel / 8);
    unsigned v = scale(rgb >> 16, &var.red) | scale((rgb >> 8) & 0xFF, &var.green) |
                 scale(rgb & 0xFF, &var.blue);

    if (var.bits_per_pixel == 32) {
        *(uint32_t *) p = v;
    } else if (var.bits_per_pixel == 16) {
        *(uint16_t *) p = (uint16_t) v;
    } else {
        p[0] = (unsigned char) v;
        p[1] = (unsigned char) (v >> 8);
        p[2] = (unsigned char) (v >> 16);
    }
}

/* Color bars, then red, green, blue and gray ramps, in a white frame one pixel wide */
static void draw_card(void)
{
    static const unsigned bars[8] = {
        0xFFFFFF, 0xFFFF00, 0x00FFFF, 0x00FF00, 0xFF00FF, 0xFF0000, 0x0000FF, 0x000000,
    };
    static const unsigned ramps[4] = { 0x010000, 0x000100, 0x000001, 0x010101 };
    unsigned w = var.xres, h = var.yres, half = h / 2;

    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++) {
            unsigned c;

            if (x == 0 || y == 0 || x == w - 1 || y == h - 1)
                c = 0xFFFFFF;
            else if (y < half)
                c = bars[x * 8 / w];
            else
                c = ramps[(y - half) * 4 / (h - half)] * (x * 256 / w);
            put(x, y, c);
        }
}

static void on_signal(int sig)
{
    (void) sig;
}

static void test_card(int fd)
{
    /* Without SA_RESTART: a signal ends the wait for Enter */
    struct sigaction sa = { .sa_handler = on_signal };
    int tty = open("/dev/tty", O_RDWR);
    char c;

    mem = mmap(NULL, fix.line_length * var.yres, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mem == MAP_FAILED)
        err(1, "can't map the frame buffer");
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    /* Not from a terminal on the network or on the serial line: there the console may draw over it */
    if (tty >= 0)
        ioctl(tty, KDSETMODE, KD_GRAPHICS);
    draw_card();
    while (tty >= 0 && read(tty, &c, 1) == 1 && c != '\n')
        ;
    if (tty >= 0) {
        ioctl(tty, KDSETMODE, KD_TEXT);
        close(tty);
    }
}

int main(int argc, char **argv)
{
    const char *device = "/dev/fb0";
    int opt, fd, do_list = 0, do_test = 0;

    while ((opt = getopt(argc, argv, "d:lt")) != -1) {
        switch (opt) {
        case 'd':
            device = optarg;
            break;
        case 'l':
            do_list = 1;
            break;
        case 't':
            do_test = 1;
            break;
        default:
            usage();
        }
    }
    if (argc - optind > 1 || (argc - optind) + do_list + do_test > 1)
        usage();
    fd = open(device, optind < argc || do_test ? O_RDWR : O_RDONLY);
    if (fd < 0)
        err(1, "%s", device);
    get_info(fd);
    if (do_list)
        list(fd);
    else if (do_test)
        test_card(fd);
    else if (optind < argc)
        set(fd, argv[optind]);
    else
        show(device);

    return 0;
}
