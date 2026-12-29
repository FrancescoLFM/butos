/*
 * fbset - show or change the video mode of the frame buffer
 *
 *   fbset [-d device]                      the current mode
 *   fbset [-d device] -l                   the modes of the card
 *   fbset [-d device] WIDTHxHEIGHT[xBPP]   sets a mode; the console follows
 *   fbset [-d device] -t                   test card, until Enter
 *   fbset [-d device] -a on|off            whether the card draws by itself (root)
 *   fbset [-d device] -a auto              on, if the driver was tried on such a card
 *   fbset [-d device] -a test              checks what it draws, and how fast it is
 */
#include <err.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <butos/fb.h>

static struct fb_var_screeninfo var;
static struct fb_fix_screeninfo fix;

static void usage(void)
{
    fprintf(stderr, "usage: fbset [-d device] [-l | -t | -a on|off|auto|test | WIDTHxHEIGHT[xBPP]]\n");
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
    if (var.pixclock != 0) {
        double total = (double) (var.xres + var.left_margin + var.right_margin + var.hsync_len) *
                       (var.yres + var.upper_margin + var.lower_margin + var.vsync_len);

        printf("    refresh  %.2f Hz\n", 1e12 / var.pixclock / total);
    }
    printf("    drawing  %s\n", fix.accel == FB_ACCEL_NONE ? "processor" : "card");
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

/* ---- drawing by the card ---- */

static unsigned get(unsigned x, unsigned y)
{
    const unsigned char *p = mem + y * fix.line_length + x * (var.bits_per_pixel / 8);

    if (var.bits_per_pixel == 32)
        return *(const uint32_t *) p & 0xFFFFFF;
    if (var.bits_per_pixel == 16)
        return *(const uint16_t *) p & (var.green.length == 5 ? 0x7FFF : 0xFFFF);
    return p[0] | p[1] << 8 | p[2] << 16;
}

static double now(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double) t.tv_sec + (double) t.tv_nsec / 1e9;
}

static void fill(int fd, unsigned x, unsigned y, unsigned w, unsigned h, unsigned color)
{
    struct fb_fillrect r = { x, y, w, h, color, 0 };

    if (ioctl(fd, FBIO_FILLRECT, &r))
        err(1, "fill");
}

static void copy(int fd, unsigned sx, unsigned sy, unsigned dx, unsigned dy, unsigned w, unsigned h)
{
    struct fb_copyarea r = { dx, dy, w, h, sx, sy };

    if (ioctl(fd, FBIO_COPYAREA, &r))
        err(1, "copy");
}

/* The test card, with a rectangle moved over itself in the four directions */
static unsigned check(int fd)
{
    static const int moves[4][2] = { { 5, 3 }, { -5, 3 }, { 5, -3 }, { -5, -3 } };
    enum { X = 40, Y = 30, W = 200, H = 120 };
    static unsigned before[H][W];
    unsigned wrong = 0;

    for (int i = 0; i < 4; i++) {
        unsigned dx = (unsigned) (X + moves[i][0]), dy = (unsigned) (Y + moves[i][1]);

        draw_card();
        for (unsigned y = 0; y < H; y++)
            for (unsigned x = 0; x < W; x++)
                before[y][x] = get(X + x, Y + y);
        copy(fd, X, Y, dx, dy, W, H);
        for (unsigned y = 0; y < H; y++)
            for (unsigned x = 0; x < W; x++)
                wrong += get(dx + x, dy + y) != before[y][x];
    }
    fill(fd, X, Y, W, H, scale(0xC0, &var.red) | scale(0x80, &var.green) | scale(0x40, &var.blue));
    put(0, 0, 0xC08040);
    for (unsigned y = Y - 1; y <= Y + H; y++)
        for (unsigned x = X - 1; x <= X + W; x++) {
            int in = x >= X && x < X + W && y >= Y && y < Y + H;

            wrong += in != (get(x, y) == get(0, 0));
        }

    return wrong;
}

/* Millions of pixels per second: what 0 fills the screen, 1 scrolls it by a line of text */
static double speed(int fd, int what)
{
    double start = now(), t;
    unsigned n = 0;

    do {
        if (what == 0)
            fill(fd, 0, 0, var.xres, var.yres, n * 0x010204);
        else
            copy(fd, 0, 16, 0, 0, var.xres, var.yres - 16);
        n++;
        t = now() - start;
    } while (t < 1);

    return n * (double) var.xres * (var.yres - (what ? 16 : 0)) / t / 1e6;
}

/* For who can only take a picture of the screen */
static char first_wrong[80];

/* The shadow, NULL if there isn't */
static unsigned char *map_shadow(int fd)
{
    void *p = mmap(NULL, fix.line_length * var.yres, PROT_READ | PROT_WRITE, MAP_SHARED, fd, FB_SHADOW_OFFSET);

    return p == MAP_FAILED ? NULL : p;
}

static void upload(int fd, unsigned x, unsigned y, unsigned w, unsigned h)
{
    struct fb_rect r = { x, y, w, h };
    struct fb_upload u = { 1, &r };

    if (ioctl(fd, FBIO_UPLOAD, &u))
        err(1, "upload");
}

/* A copy waits for them. Of the last pixel, that nobody checks: the card may change the byte of
   a pixel that isn't a color */
static void wait_uploads(int fd)
{
    copy(fd, var.xres - 1, var.yres - 1, var.xres - 1, var.yres - 1, 1, 1);
}

/* The clock goes on by 10 ms at a time, too much for a single call */
static unsigned long long cycles(void)
{
    unsigned low, high;

    __asm__ __volatile__ ("rdtsc" : "=a" (low), "=d" (high));
    return (unsigned long long) high << 32 | low;
}

/* The whole shadow, then a part of it that has changed meanwhile */
static unsigned check_upload(int fd, unsigned char *shadow)
{
    enum { X = 33, Y = 21, W = 301, H = 207 };
    unsigned wrong = 0, bytes = var.bits_per_pixel / 8, size = fix.line_length * var.yres;

    for (unsigned turn = 0; turn < 2; turn++) {
        for (unsigned i = 0; i < size; i++)
            shadow[i] = (unsigned char) (i * 7 + i / 4099 + turn * 85);
        if (turn == 0)
            upload(fd, 0, 0, var.xres, var.yres);
        else
            upload(fd, X, Y, W, H);
        wait_uploads(fd);
        for (unsigned y = 0; y < H + 40; y++)
            for (unsigned x = 0; x < (W + 40) * bytes; x++) {
                unsigned i = y * fix.line_length + x;
                int in = turn == 0 || (x >= X * bytes && x < (X + W) * bytes && y >= Y && y < Y + H);

                /* What was there before is that of the other turn */
                unsigned char want = (unsigned char) (shadow[i] - (in ? 0 : 85));

                if (mem[i] != want && wrong++ == 0)
                    snprintf(first_wrong, sizeof(first_wrong), "upload %u: byte %u of line %u is %02x, not %02x",
                             turn, x, y, mem[i], want);
            }
    }

    return wrong;
}

static void test_upload(int fd, unsigned char *shadow, double *speed, double *busy)
{
    unsigned long long first = cycles(), before, sum = 0;
    double start = now(), t;
    unsigned n = 0;

    do {
        upload(fd, 0, 0, var.xres, var.yres);
        n++;
        t = now() - start;
    } while (t < 1);
    *speed = n * (double) var.xres * var.yres / t / 1e6;
    /* Cycles in a microsecond */
    t = (double) (cycles() - first) / t / 1e6;
    wait_uploads(fd);

    /* When the card has nothing else to do, how long the program has to wait */
    for (unsigned i = 0; i < 50; i++) {
        memset(shadow, (int) i * 5, fix.line_length * var.yres);
        before = cycles();
        upload(fd, 0, 0, var.xres, var.yres);
        sum += cycles() - before;
        wait_uploads(fd);
    }
    *busy = (double) sum / 50 / t;
}

static void accel(int fd, const char *what)
{
    double uploads = 0, busy = 0;
    unsigned char *shadow;
    unsigned wrong;
    double fills, copies;
    int tty;

    if (!strcmp(what, "on") || !strcmp(what, "off")) {
        if (ioctl(fd, FBIO_ACCEL, !strcmp(what, "on")))
            err(1, "can't change who draws (see dmesg)");
        return;
    }
    if (!strcmp(what, "auto")) {
        /* Nothing to say when there is no such card */
        if (ioctl(fd, FBIO_ACCEL, FB_ACCEL_IF_TESTED) && errno != ENODEV)
            err(1, "the card doesn't draw (see dmesg)");
        return;
    }
    if (strcmp(what, "test"))
        usage();
    mem = mmap(NULL, fix.line_length * var.yres, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mem == MAP_FAILED)
        err(1, "can't map the frame buffer");
    tty = open("/dev/tty", O_RDWR);
    if (tty >= 0)
        ioctl(tty, KDSETMODE, KD_GRAPHICS);
    wrong = check(fd);
    fills = speed(fd, 0);
    copies = speed(fd, 1);
    shadow = map_shadow(fd);
    if (shadow != NULL) {
        wrong += check_upload(fd, shadow);
        test_upload(fd, shadow, &uploads, &busy);
    }
    if (tty >= 0) {
        ioctl(tty, KDSETMODE, KD_TEXT);
        close(tty);
    }
    /* It is turned off by an error */
    get_info(fd);
    printf("%s: %u wrong pixels, fill %.0f, copy %.0f million pixels per second\n",
           fix.accel == FB_ACCEL_NONE ? "processor" : "card", wrong, fills, copies);
    if (shadow != NULL)
        printf("upload from memory %.0f million pixels per second, %.0f us of the program for a screen\n",
               uploads, busy);
    else
        printf("no upload from memory\n");
    if (first_wrong[0])
        printf("%s\n", first_wrong);
    if (wrong != 0)
        exit(1);
}

int main(int argc, char **argv)
{
    const char *device = "/dev/fb0", *do_accel = NULL;
    int opt, fd, do_list = 0, do_test = 0;

    while ((opt = getopt(argc, argv, "a:d:lt")) != -1) {
        switch (opt) {
        case 'a':
            do_accel = optarg;
            break;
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
    if (argc - optind > 1 || (argc - optind) + do_list + do_test + (do_accel != NULL) > 1)
        usage();
    fd = open(device, optind < argc || do_test || do_accel ? O_RDWR : O_RDONLY);
    if (fd < 0)
        err(1, "%s", device);
    get_info(fd);
    if (do_list)
        list(fd);
    else if (do_accel)
        accel(fd, do_accel);
    else if (do_test)
        test_card(fd);
    else if (optind < argc)
        set(fd, argv[optind]);
    else
        show(device);

    return 0;
}
