/* /dev/fb0: information, modes, mmap, read and write, and who owns the screen */
#include "rt.h"
#include <butos/fb.h>

#define FB          "/dev/fb0"
#define PATTERN     0x00A5C33Cu

static struct fb_var_screeninfo var;
static struct fb_fix_screeninfo fix;

static void get_info(int fd)
{
    CHECK_EQ(sc3(ioctl, fd, FBIOGET_VSCREENINFO, &var), 0);
    CHECK_EQ(sc3(ioctl, fd, FBIOGET_FSCREENINFO, &fix), 0);
    CHECK(var.xres >= 320 && var.yres >= 200);
    CHECK(var.bits_per_pixel == 16 || var.bits_per_pixel == 24 || var.bits_per_pixel == 32);
    CHECK(fix.line_length >= var.xres * var.bits_per_pixel / 8);
    CHECK(fix.smem_len >= fix.line_length * var.yres_virtual && (fix.smem_len & 4095) == 0);
    CHECK(var.yres_virtual >= var.yres);
    CHECK(var.red.length >= 5 && var.green.length >= 5 && var.blue.length >= 5);
    CHECK(var.red.offset != var.blue.offset);
}

static int write_byte(void *p)
{
    *(volatile char *) p = 1;
    return 0;
}

/* The mapping survives fork and is the same memory, not a copy */
static int child_writes(void *p)
{
    *(volatile unsigned *) p = ~PATTERN;
    return 0;
}

static void test_memory(int fd)
{
    volatile unsigned *mem, *part;
    unsigned v, frames;
    char *ro;
    int status, rofd;

    frames = fix.line_length * var.yres;
    mem = (void *) sc6(mmap, 0, frames, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    CHECK((unsigned long) mem < 0xC0000000UL);
    for (unsigned i = 0; i < frames / 4; i += 997)
        mem[i] = PATTERN ^ i;
    for (unsigned i = 0; i < frames / 4; i += 997)
        CHECK_EQ(mem[i], PATTERN ^ i);

    /* The same bytes through read, write and a mapping at an offset */
    mem[1024] = PATTERN;
    CHECK_EQ(sc3(lseek, fd, 4096, 0), 4096);
    CHECK_EQ(sc3(read, fd, &v, 4), 4);
    CHECK_EQ(v, PATTERN);
    v = 0x00123456;
    CHECK_EQ(sc4(pwrite, fd, &v, 4, 4096), 4);
    CHECK_EQ(mem[1024], 0x00123456);
    part = (void *) sc6(mmap, 0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 4096);
    CHECK((unsigned long) part < 0xC0000000UL);
    CHECK_EQ(part[0], 0x00123456);

    status = wait_for(spawn(child_writes, (void *) part));
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    CHECK_EQ(mem[1024], ~PATTERN);

    /* Part of a mapping can go; what is left still points to the right place */
    CHECK_EQ(sc2(munmap, mem, 4096), 0);
    CHECK_EQ(mem[1024], ~PATTERN);
    status = wait_for(spawn(write_byte, (void *) mem));
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
    CHECK_EQ(sc2(munmap, (char *) mem + 4096, frames), 0);
    CHECK_EQ(sc2(munmap, part, 4096), 0);

    /* The end of the memory */
    CHECK_EQ(sc3(lseek, fd, 0, 2), (long) fix.smem_len);
    CHECK_EQ(sc3(read, fd, &v, 4), 0);
    CHECK_EQ(sc3(write, fd, &v, 4), -ENOSPC);
    CHECK_EQ(sc6(mmap, 0, 8192, PROT_READ, MAP_SHARED, fd, fix.smem_len - 4096), -EINVAL);
    CHECK_EQ(sc6(mmap, 0, 0xB0000000UL, PROT_READ, MAP_SHARED, fd, 0), -EINVAL);
    CHECK_EQ(sc6(mmap, 0, 4096, PROT_READ, MAP_PRIVATE, fd, 0), -EINVAL);

    /* A read-only descriptor gives neither a writable mapping nor one that becomes so */
    rofd = (int) sc3(open, FB, O_RDONLY, 0);
    CHECK(rofd >= 0);
    CHECK_EQ(sc6(mmap, 0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, rofd, 0), -EACCES);
    ro = (char *) sc6(mmap, 0, 4096, PROT_READ, MAP_SHARED, rofd, 0);
    CHECK((unsigned long) ro < 0xC0000000UL);
    CHECK_EQ(sc3(mprotect, ro, 4096, PROT_READ | PROT_WRITE), -EACCES);
    status = wait_for(spawn(write_byte, ro));
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
    CHECK_EQ(sc3(ioctl, rofd, FBIOPUT_VSCREENINFO, &var), -EACCES);
    CHECK_EQ(sc2(munmap, ro, 4096), 0);
    CHECK_EQ(sc1(close, rofd), 0);
}

static void fill(int fd, unsigned x, unsigned y, unsigned w, unsigned h, unsigned color, int expect)
{
    struct fb_fillrect r = { x, y, w, h, color, 0 };

    CHECK_EQ(sc3(ioctl, fd, FBIO_FILLRECT, &r), expect);
}

static unsigned pixel(int fd, unsigned x, unsigned y)
{
    unsigned bytes = var.bits_per_pixel / 8, v = 0;

    CHECK_EQ(sc4(pread, fd, &v, bytes, y * fix.line_length + x * bytes), (long) bytes);
    return v;
}

/* Rectangles, by the card or by the processor: a square moved over itself in every direction */
static void test_drawing(int fd)
{
    static const int moves[4][2] = { { 3, 2 }, { -3, 2 }, { 3, -2 }, { -3, -2 } };
    struct fb_copyarea c;
    int rofd;

    for (int i = 0; i < 4; i++) {
        fill(fd, 0, 0, 64, 64, 0x1111, 0);
        fill(fd, 20, 20, 10, 10, 0x2222, 0);
        /* So that lines and columns out of order are noticed */
        fill(fd, 22, 23, 1, 1, 0x3333, 0);
        c.sx = c.sy = 20;
        c.dx = (unsigned) (20 + moves[i][0]);
        c.dy = (unsigned) (20 + moves[i][1]);
        c.width = c.height = 10;
        CHECK_EQ(sc3(ioctl, fd, FBIO_COPYAREA, &c), 0);
        for (unsigned y = 10; y < 40; y++)
            for (unsigned x = 10; x < 40; x++) {
                int copied = x >= c.dx && x < c.dx + 10 && y >= c.dy && y < c.dy + 10;
                int old = x >= 20 && x < 30 && y >= 20 && y < 30;
                unsigned ox = copied ? x - c.dx + 20 : x, oy = copied ? y - c.dy + 20 : y;
                unsigned want = !copied && !old ? 0x1111 : ox == 22 && oy == 23 ? 0x3333 : 0x2222;

                CHECK_EQ(pixel(fd, x, y) & 0xFFFF, want);
            }
    }

    /* Up to the last pixel and not beyond */
    fill(fd, var.xres - 1, var.yres_virtual - 1, 1, 1, 0x4444, 0);
    CHECK_EQ(pixel(fd, var.xres - 1, var.yres_virtual - 1) & 0xFFFF, 0x4444);
    fill(fd, var.xres, 0, 0, 1, 0, 0);
    fill(fd, var.xres - 1, 0, 2, 1, 0, -EINVAL);
    fill(fd, 0, var.yres_virtual - 1, 1, 2, 0, -EINVAL);
    fill(fd, 1, 0, 0xFFFFFFFF, 1, 0, -EINVAL);
    c.sx = var.xres - 9;
    CHECK_EQ(sc3(ioctl, fd, FBIO_COPYAREA, &c), -EINVAL);
    rofd = (int) sc3(open, FB, O_RDONLY, 0);
    CHECK(rofd >= 0);
    fill(rofd, 0, 0, 1, 1, 0, -EACCES);
    CHECK_EQ(sc1(close, rofd), 0);
}

/* The shadow is there only with a card that can read it */
static void test_upload(int fd)
{
    struct fb_rect r[2] = { { 3, 2, 50, 20 }, { 60, 5, 1, 1 } };
    struct fb_upload u = { 2, r };
    unsigned bytes = var.bits_per_pixel / 8;
    long p = sc6(mmap, 0, fix.line_length * var.yres, PROT_READ | PROT_WRITE, MAP_SHARED, fd, FB_SHADOW_OFFSET);
    unsigned char *shadow = (unsigned char *) p;

    if (p == -ENODEV) {
        CHECK_EQ(sc3(ioctl, fd, FBIO_UPLOAD, &u), -ENODEV);
        return;
    }
    CHECK(p > 0 || p < -4095);
    fill(fd, 0, 0, 64, 64, 0x1111, 0);
    for (unsigned i = 0; i < 64 * fix.line_length; i++)
        shadow[i] = 0x55;
    CHECK_EQ(sc3(ioctl, fd, FBIO_UPLOAD, &u), 0);
    /* The changes are the point of this: another time, with something else */
    shadow[5 * fix.line_length + 60 * bytes] = 0x66;
    u.count = 1;
    u.rects = &r[1];
    CHECK_EQ(sc3(ioctl, fd, FBIO_UPLOAD, &u), 0);
    fill(fd, 63, 63, 1, 1, 0x1111, 0);
    for (unsigned y = 0; y < 30; y++)
        for (unsigned x = 0; x < 64; x++) {
            int in = x >= 3 && x < 53 && y >= 2 && y < 22;

            CHECK_EQ(pixel(fd, x, y) & 0xFFFF, x == 60 && y == 5 ? 0x5566 : in ? 0x5555 : 0x1111);
        }

    r[1].x = var.xres;
    CHECK_EQ(sc3(ioctl, fd, FBIO_UPLOAD, &u), -EINVAL);
    r[1].x = 0;
    r[1].height = 0xFFFFFFFF;
    CHECK_EQ(sc3(ioctl, fd, FBIO_UPLOAD, &u), -EINVAL);
    r[1].height = 0;
    CHECK_EQ(sc3(ioctl, fd, FBIO_UPLOAD, &u), -EINVAL);
    u.rects = (const struct fb_rect *) 0xC0100000;
    CHECK_EQ(sc3(ioctl, fd, FBIO_UPLOAD, &u), -EFAULT);
    CHECK_EQ(sc6(mmap, 0, 0x4000000, PROT_READ, MAP_SHARED, fd, FB_SHADOW_OFFSET), -EINVAL);
    CHECK_EQ(sc2(munmap, p, fix.line_length * var.yres), 0);
}

/* Takes the screen and never gives it back */
static int hog(void *unmapped)
{
    int fd = (int) sc3(open, FB, O_RDWR, 0);
    struct fb_var_screeninfo v;

    if (fd < 0 || sc3(ioctl, 0, KDSETMODE, KD_GRAPHICS))
        return 1;
    if (fix.ypanstep) {
        v = var;
        v.yoffset = 1;
        if (sc3(ioctl, fd, FBIOPAN_DISPLAY, &v))
            return 1;
    }
    return write_byte(unmapped);        /* killed by SIGSEGV */
}

static void set_mode(int fd, unsigned xres, unsigned yres, unsigned bpp)
{
    struct fb_var_screeninfo v = var;

    v.xres = v.xres_virtual = xres;
    v.yres = v.yres_virtual = yres;
    v.yoffset = 0;
    v.bits_per_pixel = bpp;
    /* Only the lengths matter to ask for 5-5-5 */
    v.green.length = bpp == 15 ? 5 : bpp == 16 ? 6 : 8;
    if (bpp == 15)
        v.bits_per_pixel = 16;
    v.activate = FB_ACTIVATE_NOW;
    CHECK_EQ(sc3(ioctl, fd, FBIOPUT_VSCREENINFO, &v), 0);
    CHECK(v.xres == xres && v.yres == yres);
}

static void test_modes(int fd)
{
    struct fb_var_screeninfo old = var, v;
    unsigned depth = old.bits_per_pixel == 16 && old.green.length == 5 ? 15 : old.bits_per_pixel;
    struct fb_modeinfo m;
    struct winsize ws;
    int n;

    for (n = 0; ; n++) {
        m.index = (unsigned) n;
        if (sc3(ioctl, fd, FBIO_GETMODE, &m))
            break;
        CHECK(m.xres > 0 && m.yres > 0 && m.bits_per_pixel >= 15);
        set_mode(fd, m.xres, m.yres, m.bits_per_pixel);
        get_info(fd);
        CHECK(var.xres == m.xres && var.yres == m.yres);
        /* The last pixel exists */
        CHECK_EQ(sc4(pwrite, fd, &m, 2, fix.line_length * var.yres - 2), 2);
        /* The console follows */
        CHECK_EQ(sc3(ioctl, 0, TIOCGWINSZ, &ws), 0);
        CHECK(ws.ws_xpixel == m.xres && ws.ws_col <= m.xres / 8 && ws.ws_row <= m.yres / 16);
    }
    CHECK(n > 0);

    /* Impossible ones change nothing */
    v = var;
    v.xres = v.xres_virtual = 123457;
    CHECK_EQ(sc3(ioctl, fd, FBIOPUT_VSCREENINFO, &v), -EINVAL);
    v = var;
    v.bits_per_pixel = 7;
    CHECK_EQ(sc3(ioctl, fd, FBIOPUT_VSCREENINFO, &v), -EINVAL);
    /* Nor does a test */
    v = old;
    v.activate = FB_ACTIVATE_TEST;
    CHECK_EQ(sc3(ioctl, fd, FBIOPUT_VSCREENINFO, &v), 0);
    CHECK_EQ(sc3(ioctl, fd, FBIOGET_VSCREENINFO, &v), 0);
    CHECK(v.xres == var.xres && v.yres == var.yres);

    set_mode(fd, old.xres, old.yres, depth);
    get_info(fd);
    CHECK(var.xres == old.xres && var.yres == old.yres);

    if (fix.ypanstep) {
        v = var;
        v.yoffset = var.yres_virtual - var.yres;
        CHECK_EQ(sc3(ioctl, fd, FBIOPAN_DISPLAY, &v), 0);
        CHECK_EQ(sc3(ioctl, fd, FBIOGET_VSCREENINFO, &v), 0);
        CHECK_EQ(v.yoffset, var.yres_virtual - var.yres);
        v.yoffset++;
        CHECK_EQ(sc3(ioctl, fd, FBIOPAN_DISPLAY, &v), -EINVAL);
        v.yoffset = 0;
        CHECK_EQ(sc3(ioctl, fd, FBIOPAN_DISPLAY, &v), 0);
    }
}

int main(int argc, char **argv, char **envp)
{
    int fd, mode;

    (void) argc;
    (void) argv;
    (void) envp;

    fd = (int) sc3(open, FB, O_RDWR, 0);
    if (fd == -ENOENT) {
        rt_printf("fb: no frame buffer\n");
        return 0;
    }
    CHECK(fd >= 0);
    get_info(fd);

    CHECK_EQ(sc3(ioctl, 0, KDGETMODE, &mode), 0);
    CHECK_EQ(mode, KD_TEXT);
    CHECK_EQ(sc3(ioctl, 0, KDSETMODE, 7), -EINVAL);
    CHECK_EQ(sc3(ioctl, 0, KDSETMODE, KD_GRAPHICS), 0);
    CHECK_EQ(sc3(ioctl, 0, KDGETMODE, &mode), 0);
    CHECK_EQ(mode, KD_GRAPHICS);

    test_memory(fd);
    test_drawing(fd);
    test_upload(fd);
    test_modes(fd);

    /* Closing the last descriptor gives the screen back to the console */
    CHECK_EQ(sc1(close, fd), 0);
    CHECK_EQ(sc3(ioctl, 0, KDGETMODE, &mode), 0);
    CHECK_EQ(mode, KD_TEXT);

    /* Also when who had it crashes */
    mode = wait_for(spawn(hog, (void *) 16));
    CHECK(WIFSIGNALED(mode) && WTERMSIG(mode) == SIGSEGV);
    CHECK_EQ(sc3(ioctl, 0, KDGETMODE, &mode), 0);
    CHECK_EQ(mode, KD_TEXT);
    fd = (int) sc3(open, FB, O_RDONLY, 0);
    CHECK(fd >= 0);
    get_info(fd);
    CHECK_EQ(var.yoffset, 0);
    CHECK_EQ(sc1(close, fd), 0);
    rt_printf("fb: ok\n");
    return 0;
}
