#include <drivers/video/fb.h>
#include <drivers/video/fbcon.h>
#include <drivers/console.h>
#include <fs/vfs.h>
#include <arch/cpu.h>
#include <arch/uaccess.h>
#include <mm/pmm.h>
#include <libs/print.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/poll.h>

/* "WIDTHxHEIGHT[xBPP]", or "text" to stay on the VGA text screen (make VIDEO=...) */
#ifndef VIDEO_DEFAULT
#define VIDEO_DEFAULT   "1024x768"
#endif

static struct fb the_fb;
static struct fb *fb0;
static int opens;

struct fb *fb_device(void)
{
    return fb0;
}

void fb_set_channels(struct fb_mode *m)
{
    uint32_t r = 8, g = 8, b = 8;

    if (m->bpp <= 16) {
        r = b = 5;
        g = m->bpp == 16 ? 6 : 5;
    }
    m->blue = (struct fb_bitfield) { 0, b, 0 };
    m->green = (struct fb_bitfield) { b, g, 0 };
    m->red = (struct fb_bitfield) { b + g, r, 0 };
    m->transp = (struct fb_bitfield) { 0, 0, 0 };
}

static int switch_mode(struct fb *fb, const struct fb_mode *m)
{
    uint32_t flags = irq_save();
    int err = fb->ops->set_mode(fb, m);

    if (!err) {
        fb->mode = *m;
        fb->yoffset = 0;
        memset((void *) fb->mem, 0, m->pitch * m->yres);
        fbcon_mode_changed(fb);
    } else if (fb->mode.xres) {
        /* The card may be half way: back to where it was */
        fb->ops->set_mode(fb, &fb->mode);
        fbcon_mode_changed(fb);
    }
    irq_restore(flags);

    return err;
}

/* ---- boot ---- */

static uint32_t parse_number(const char **s)
{
    uint32_t n = 0;

    while (**s >= '0' && **s <= '9')
        n = n * 10 + (uint32_t) (*(*s)++ - '0');
    if (**s == 'x')
        (*s)++;

    return n;
}

/* The mode asked for, or the largest that isn't larger, or the first one */
static int choose_mode(struct fb *fb, const char *s, struct fb_mode *m)
{
    struct fb_mode candidate;
    uint32_t xres, yres;

    memset(m, 0, sizeof(*m));
    xres = m->xres = parse_number(&s);
    yres = m->yres = parse_number(&s);
    m->bpp = parse_number(&s);
    if (!fb->ops->find_mode(fb, m))
        return 0;
    m->bpp = 0;
    if (!fb->ops->find_mode(fb, m))
        return 0;

    m->xres = 0;
    for (uint32_t i = 0; !fb->ops->get_mode(fb, i, &candidate); i++) {
        uint32_t area = candidate.xres * candidate.yres, best = m->xres * m->yres;

        if (m->xres == 0 || (candidate.xres <= xres && candidate.yres <= yres &&
                             (area > best || (area == best && candidate.bpp > m->bpp))))
            *m = candidate;
    }

    return m->xres ? 0 : -EINVAL;
}

void video_init(void)
{
    struct fb *fb = &the_fb;
    struct fb_mode m;

    if (!strcmp(VIDEO_DEFAULT, "text"))
        return;
    /* While the card is still in text mode, as the BIOS left it */
    fbcon_load_font();
    if (!bochs_probe(fb) && !vbe_probe(fb))
        return;
    if (choose_mode(fb, VIDEO_DEFAULT, &m) || switch_mode(fb, &m)) {
        printk("fb0: %s: no usable mode\n", fb->name);
        return;
    }
    fb0 = fb;
    printk("fb0: %s, %ux%u, %u bits per pixel, %u KiB at 0x%08x\n", fb->name, fb->mode.xres, fb->mode.yres,
           fb->mode.bpp, (unsigned) (fb->size >> 10), fb->phys);
}

/* ---- /dev/fb0 ---- */

static ssize_t fb_transfer(uint8_t *buf, size_t n, off_t *pos, int write)
{
    if (*pos < 0)
        return -EINVAL;
    if ((size_t) *pos >= fb0->size)
        return write && n > 0 ? -ENOSPC : 0;
    n = MIN(n, fb0->size - (size_t) *pos);
    if (write)
        memcpy((void *) (fb0->mem + *pos), buf, n);
    else
        memcpy(buf, (void *) (fb0->mem + *pos), n);
    *pos += (off_t) n;

    return (ssize_t) n;
}

static ssize_t fb_read(struct file *f, void *buf, size_t n, off_t *pos)
{
    (void) f;
    return fb_transfer(buf, n, pos, 0);
}

static ssize_t fb_write(struct file *f, const void *buf, size_t n, off_t *pos)
{
    (void) f;
    return fb_transfer((uint8_t *) buf, n, pos, 1);
}

static int fb_mmap(struct file *f, off_t off, size_t len, uintptr_t *phys)
{
    (void) f;
    if ((size_t) off >= fb0->size || len > fb0->size - (size_t) off)
        return -EINVAL;
    *phys = fb0->phys + (uintptr_t) off;

    return 0;
}

static void get_var(const struct fb_mode *m, uint32_t yoffset, struct fb_var_screeninfo *v)
{
    memset(v, 0, sizeof(*v));
    v->xres = v->xres_virtual = m->xres;
    v->yres = m->yres;
    v->yres_virtual = m->yres_virtual;
    v->yoffset = yoffset;
    /* Like Linux: 15 bits per pixel are 16 with shorter channels */
    v->bits_per_pixel = m->bpp == 15 ? 16 : m->bpp;
    v->red = m->red;
    v->green = m->green;
    v->blue = m->blue;
    v->transp = m->transp;
    v->width = v->height = 0xFFFFFFFFu;
}

static void get_fix(struct fb_fix_screeninfo *fix)
{
    memset(fix, 0, sizeof(*fix));
    strncpy(fix->id, fb0->name, sizeof(fix->id) - 1);
    fix->smem_start = fb0->phys;
    fix->smem_len = fb0->size;
    fix->type = FB_TYPE_PACKED_PIXELS;
    fix->visual = FB_VISUAL_TRUECOLOR;
    fix->ypanstep = fb0->ops->pan != NULL;
    fix->line_length = fb0->mode.pitch;
}

static int pan(uint32_t xoffset, uint32_t yoffset)
{
    int err;

    if (xoffset != 0 || yoffset > fb0->mode.yres_virtual - fb0->mode.yres)
        return -EINVAL;
    if (yoffset == fb0->yoffset)
        return 0;
    if (fb0->ops->pan == NULL)
        return -EINVAL;
    err = fb0->ops->pan(fb0, yoffset);
    if (!err)
        fb0->yoffset = yoffset;

    return err;
}

static int put_var(struct fb_var_screeninfo *v)
{
    struct fb_mode m;
    int err;

    memset(&m, 0, sizeof(m));
    m.xres = v->xres;
    m.yres = v->yres;
    m.bpp = v->bits_per_pixel;
    if (m.bpp == 16 && v->green.length == 5)
        m.bpp = 15;
    if (m.xres == 0 || m.yres == 0)
        return -EINVAL;
    err = fb0->ops->find_mode(fb0, &m);
    if (err)
        return err;
    if (v->xres_virtual > m.xres || v->yres_virtual > m.yres_virtual)
        return -EINVAL;
    if ((v->activate & FB_ACTIVATE_MASK) == FB_ACTIVATE_NOW) {
        if (m.xres != fb0->mode.xres || m.yres != fb0->mode.yres || m.bpp != fb0->mode.bpp)
            err = switch_mode(fb0, &m);
        if (!err)
            err = pan(v->xoffset, v->yoffset);
    }
    get_var(&m, fb0->yoffset, v);

    return err;
}

static int fb_ioctl(struct file *f, unsigned long request, unsigned long arg)
{
    void *user = (void *) arg;
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    struct fb_modeinfo info;
    struct fb_mode m;
    int err;

    /* A reader may look, only a writer may change what is on the screen */
    if ((f->flags & O_ACCMODE) == O_RDONLY &&
        (request == FBIOPUT_VSCREENINFO || request == FBIOPAN_DISPLAY))
        return -EACCES;
    switch (request) {
    case FBIOGET_VSCREENINFO:
        get_var(&fb0->mode, fb0->yoffset, &var);
        return copy_to_user(user, &var, sizeof(var)) ? -EFAULT : 0;
    case FBIOGET_FSCREENINFO:
        get_fix(&fix);
        return copy_to_user(user, &fix, sizeof(fix)) ? -EFAULT : 0;
    case FBIOPUT_VSCREENINFO:
        if (copy_from_user(&var, user, sizeof(var)))
            return -EFAULT;
        err = put_var(&var);
        if (err)
            return err;
        return copy_to_user(user, &var, sizeof(var)) ? -EFAULT : 0;
    case FBIOPAN_DISPLAY:
        if (copy_from_user(&var, user, sizeof(var)))
            return -EFAULT;
        return pan(var.xoffset, var.yoffset);
    case FBIO_GETMODE:
        if (copy_from_user(&info, user, sizeof(info)))
            return -EFAULT;
        err = fb0->ops->get_mode(fb0, info.index, &m);
        if (err)
            return err;
        info.xres = m.xres;
        info.yres = m.yres;
        info.bits_per_pixel = m.bpp;
        return copy_to_user(user, &info, sizeof(info)) ? -EFAULT : 0;
    default:
        return -ENOTTY;
    }
}

static int fb_poll(struct file *f, int events)
{
    (void) f;
    return events & (POLLIN | POLLOUT);
}

static int fb_stat(struct file *f, struct stat *st)
{
    int err = vnode_file_stat(f, st);

    /* For lseek(SEEK_END) */
    if (!err)
        st->st_size = (off_t) fb0->size;

    return err;
}

/* Whoever was drawing is gone, even if it was killed: the console gets the screen back */
static void fb_close(struct file *f)
{
    (void) f;
    if (--opens > 0)
        return;
    pan(0, 0);
    console_set_graphics(0);
}

static const struct file_ops fb_file_ops = {
    .read = fb_read,
    .write = fb_write,
    .ioctl = fb_ioctl,
    .poll = fb_poll,
    .stat = fb_stat,
    .mmap = fb_mmap,
    .close = fb_close,
};

int fb_open(struct file *f)
{
    if (fb0 == NULL)
        return -ENXIO;
    f->ops = &fb_file_ops;
    opens++;

    return 0;
}
