#include <drivers/video/fb.h>
#include <drivers/video/fbcon.h>
#include <drivers/console.h>
#include <fs/vfs.h>
#include <arch/cpu.h>
#include <arch/uaccess.h>
#include <drivers/pci.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <proc/cred.h>
#include <libs/print.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/poll.h>

/* "WIDTHxHEIGHT[xBPP]", "auto" for what suits the monitor, or "text" to stay on the VGA text screen
   (make VIDEO=...) */
#ifndef VIDEO_DEFAULT
#define VIDEO_DEFAULT   "auto"
#endif

static struct fb the_fb;
static struct fb *fb0;
static int opens;

#define PCI_CLASS_DISPLAY   0x03
#define PCI_DISPLAY_VGA     0x00
#define PCI_DISPLAY_3D      0x02    /* the second card of some laptops */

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

/* VESA E-EDID 1.3 */
int fb_parse_edid(const uint8_t *edid, struct fb_timing *t)
{
    static const uint8_t header[8] = { 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0 };
    const uint8_t *d = edid + 54;
    uint8_t sum = 0;

    if (memcmp(edid, header, sizeof(header)))
        return -EINVAL;
    for (int i = 0; i < FB_EDID_SIZE; i++)
        sum = (uint8_t) (sum + edid[i]);
    /* The first detailed timing; not one that is interlaced */
    if (sum != 0 || (d[0] | d[1]) == 0 || (d[17] & 0x80))
        return -EINVAL;
    t->khz = (d[0] | (uint32_t) d[1] << 8) * 10;
    t->xres = d[2] | (d[4] & 0xF0u) << 4;
    t->xtotal = t->xres + (d[3] | (d[4] & 0x0Fu) << 8);
    t->yres = d[5] | (d[7] & 0xF0u) << 4;
    t->ytotal = t->yres + (d[6] | (d[7] & 0x0Fu) << 8);

    return 0;
}

/* ---- drawing ---- */

/* No more than the largest screen needs, and not on a small computer */
#define SHADOW_MAX  (16u << 20)

static void make_shadow(struct fb *fb)
{
    size_t size = ALIGN_DOWN(MIN(fb->size, SHADOW_MAX), PAGE_SIZE);
    uintptr_t phys;

    if (fb->shadow != NULL || fb->accel->upload == NULL || pmm_free_frames() < size / PAGE_SIZE * 8)
        return;
    phys = pmm_alloc_contig(size / PAGE_SIZE);
    if (phys == 0)
        return;
    fb->shadow = phys_to_virt(phys);
    fb->shadow_size = size;
    memset(fb->shadow, 0, size);
}

static int set_accel(struct fb *fb, int on)
{
    uint32_t flags;
    int err = 0;

    if (fb->accel == NULL)
        return on ? -ENODEV : 0;
    flags = irq_save();
    if (on && !fb->accel_on) {
        make_shadow(fb);
        err = fb->accel->start(fb);
        fb->accel_on = !err;
    } else if (!on && fb->accel_on) {
        fb->accel_on = 0;
        fb->accel->stop(fb);
    }
    irq_restore(flags);

    return err;
}

/* Off while the card works: a kernel message meanwhile is drawn by the processor. And it stays
   off after an error */
#define TRY_ACCEL(FB, CALL) do {                    \
        uint32_t flags_ = irq_save();               \
        int done_ = 0;                              \
        if ((FB)->accel_on) {                       \
            (FB)->accel_on = 0;                     \
            done_ = !(CALL);                        \
            (FB)->accel_on = done_;                 \
            if (!done_)                             \
                (FB)->accel->stop(FB);              \
        }                                           \
        irq_restore(flags_);                        \
        if (done_)                                  \
            return;                                 \
    } while (0)

void fb_fill(struct fb *fb, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    uint32_t bytes = (fb->mode.bpp + 7) / 8;
    volatile uint8_t *line = fb->mem + y * fb->mode.pitch + x * bytes;

    TRY_ACCEL(fb, fb->accel->fill(fb, x, y, w, h, color));
    for (; h > 0; h--, line += fb->mode.pitch) {
        if (bytes == 4) {
            for (uint32_t i = 0; i < w; i++)
                ((volatile uint32_t *) line)[i] = color;
        } else if (bytes == 2) {
            for (uint32_t i = 0; i < w; i++)
                ((volatile uint16_t *) line)[i] = (uint16_t) color;
        } else {
            for (uint32_t i = 0; i < w * 3; i += 3) {
                line[i] = (uint8_t) color;
                line[i + 1] = (uint8_t) (color >> 8);
                line[i + 2] = (uint8_t) (color >> 16);
            }
        }
    }
}

void fb_copy(struct fb *fb, uint32_t sx, uint32_t sy, uint32_t dx, uint32_t dy, uint32_t w, uint32_t h)
{
    uint32_t bytes = (fb->mode.bpp + 7) / 8, pitch = fb->mode.pitch;

    TRY_ACCEL(fb, fb->accel->copy(fb, sx, sy, dx, dy, w, h));
    for (uint32_t i = 0; i < h; i++) {
        /* Lines not copied yet must not be overwritten */
        uint32_t y = dy > sy ? h - 1 - i : i;

        memmove((void *) (fb->mem + (dy + y) * pitch + dx * bytes),
                (void *) (fb->mem + (sy + y) * pitch + sx * bytes), w * bytes);
    }
}

static void copy_shadow(struct fb *fb, const struct fb_rect *r)
{
    uint32_t bytes = (fb->mode.bpp + 7) / 8, pitch = fb->mode.pitch, offset = r->y * pitch + r->x * bytes;

    for (uint32_t i = 0; i < r->height; i++, offset += pitch)
        memcpy((void *) (fb->mem + offset), fb->shadow + offset, r->width * bytes);
}

void fb_upload(struct fb *fb, const struct fb_rect *rects, size_t n)
{
    struct fb_rect all = { 0, 0, fb->mode.xres, MIN(fb->mode.yres, fb->shadow_size / fb->mode.pitch) };
    uint32_t flags = irq_save();
    int done = 0;

    if (fb->accel_on && fb->uploads) {
        fb->accel_on = 0;
        done = !fb->accel->upload(fb, rects, n);
        fb->accel_on = done;
        if (!done) {
            fb->accel->stop(fb);
            /* The previous ones may be lost too */
            rects = &all;
            n = 1;
        }
    }
    irq_restore(flags);
    for (size_t i = 0; !done && i < n; i++)
        copy_shadow(fb, &rects[i]);
}

static int switch_mode(struct fb *fb, const struct fb_mode *m)
{
    uint32_t flags = irq_save();
    int accelerated = fb->accel_on, err;

    set_accel(fb, 0);
    err = fb->ops->set_mode(fb, m);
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
    /* A depth the card can't draw with is not an error */
    if (accelerated)
        set_accel(fb, 1);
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

/* The native mode of the monitor, else the largest with the same shape: anything else is
   stretched. -errno if nothing is known, or better than FALLBACK */
#define FALLBACK    "1024x768"
static int choose_native(struct fb *fb, struct fb_mode *m)
{
    const struct fb_timing *p = &fb->panel;
    struct fb_mode c;

    memset(m, 0, sizeof(*m));
    if (p->xres == 0)
        return -ENODEV;
    m->xres = p->xres;
    m->yres = p->yres;
    if (!fb->ops->find_mode(fb, m))
        return 0;
    m->xres = 0;
    printk("fb0: no mode for the %ux%u of the monitor, only", (unsigned) p->xres, (unsigned) p->yres);
    for (uint32_t i = 0; !fb->ops->get_mode(fb, i, &c); i++) {
        uint32_t a = c.xres * p->yres, b = c.yres * p->xres, area = c.xres * c.yres;

        printk(" %ux%ux%u", (unsigned) c.xres, (unsigned) c.yres, (unsigned) c.bpp);
        if (c.xres > p->xres || c.yres > p->yres || (a > b ? a - b : b - a) > a / 50 || area < 1024 * 768)
            continue;
        if (area > m->xres * m->yres || (area == m->xres * m->yres && c.bpp > m->bpp))
            *m = c;
    }
    printk("\n");

    return m->xres ? 0 : -ENODEV;
}

static int set_first_mode(struct fb *fb)
{
    struct fb_mode m;

    if (strcmp(VIDEO_DEFAULT, "auto"))
        return choose_mode(fb, VIDEO_DEFAULT, &m) || switch_mode(fb, &m);
    if (!choose_native(fb, &m) && !switch_mode(fb, &m))
        return 0;

    return choose_mode(fb, FALLBACK, &m) || switch_mode(fb, &m);
}

/* Timings of the current mode, all 0 if nobody knows */
static void get_timing(struct fb *fb, struct fb_timing *t)
{
    if (fb->accel != NULL && fb->accel->timing != NULL && !fb->accel->timing(fb, t))
        return;
    if (fb->panel.xres == fb->mode.xres && fb->panel.yres == fb->mode.yres)
        *t = fb->panel;
    else
        memset(t, 0, sizeof(*t));
}

static void print_card(const struct pci_func *f, void *arg)
{
    (void) arg;
    printk("video: card %04x:%04x at %02x:%02x.%u\n", f->vendor_id, f->device_id, f->bus, f->device, f->function);
}

void video_init(void)
{
    struct fb *fb = &the_fb;
    struct fb_timing t;

    /* Even without a driver for it: dmesg says what a real computer has */
    pci_find_class(PCI_CLASS_DISPLAY, PCI_DISPLAY_VGA, print_card, NULL);
    pci_find_class(PCI_CLASS_DISPLAY, PCI_DISPLAY_3D, print_card, NULL);
    if (!strcmp(VIDEO_DEFAULT, "text"))
        return;
    /* While the card is still in text mode, as the BIOS left it */
    fbcon_load_font();
    if (!bochs_probe(fb) && !vbe_probe(fb))
        return;
    nv50_probe(fb);
    /* Without an EDID: the BIOS has already turned on the panel, which has only one size. Not so
       a monitor in text mode, but its timings have fewer lines */
    if (fb->panel.xres == 0 && fb->accel != NULL && fb->accel->timing != NULL &&
        !fb->accel->timing(fb, &t) && t.yres >= 600)
        fb->panel = t;
    if (set_first_mode(fb)) {
        printk("fb0: %s: no usable mode\n", fb->name);
        return;
    }
    fb0 = fb;
    printk("fb0: %s, %ux%u, %u bits per pixel, %u KiB at 0x%08x\n", fb->name, fb->mode.xres, fb->mode.yres,
           fb->mode.bpp, (unsigned) (fb->size >> 10), fb->phys);
    get_timing(fb, &t);
    if (fb->panel.xres != 0)
        printk("fb0: monitor of %ux%u\n", (unsigned) fb->panel.xres, (unsigned) fb->panel.yres);
    if (t.khz != 0)
        printk("fb0: timings %ux%u (%ux%u in all), %u kHz: %u Hz\n", (unsigned) t.xres, (unsigned) t.yres,
               (unsigned) t.xtotal, (unsigned) t.ytotal, (unsigned) t.khz,
               (unsigned) ((t.khz * 1000 / t.xtotal + t.ytotal / 2) / t.ytotal));
    if (fb->accel != NULL)
        printk("fb0: %s can draw by itself%s\n", fb->accel->name,
               fb->accel_tested ? "" : ", \"fbset -a on\" to try it");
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
    if (off >= FB_SHADOW_OFFSET) {
        off -= FB_SHADOW_OFFSET;
        if (fb0->shadow == NULL)
            return -ENODEV;
        if ((size_t) off >= fb0->shadow_size || len > fb0->shadow_size - (size_t) off)
            return -EINVAL;
        *phys = virt_to_phys(fb0->shadow) + (uintptr_t) off;
        return 0;
    }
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
    fix->accel = fb0->accel_on ? FB_ACCEL_BUTOS : FB_ACCEL_NONE;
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

/* Of a panel that stretches the image they don't match the mode: only the totals count */
static void add_timing(struct fb_var_screeninfo *v)
{
    struct fb_timing t;

    get_timing(fb0, &t);
    if (t.khz == 0 || t.xtotal < v->xres || t.ytotal < v->yres)
        return;
    v->pixclock = 1000000000 / t.khz;
    v->right_margin = t.xtotal - v->xres;
    v->lower_margin = t.ytotal - v->yres;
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

static int inside(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    const struct fb_mode *m = &fb0->mode;

    return x <= m->xres && w <= m->xres - x && y <= m->yres_virtual && h <= m->yres_virtual - y;
}

static int upload(const struct fb_upload *u)
{
    struct fb_rect rects[8];
    unsigned n;

    if (fb0->shadow == NULL)
        return -ENODEV;
    for (unsigned done = 0; done < u->count; done += n) {
        n = MIN(u->count - done, (unsigned) ARR_SIZE(rects));
        if (copy_from_user(rects, u->rects + done, n * sizeof(rects[0])))
            return -EFAULT;
        for (unsigned i = 0; i < n; i++) {
            const struct fb_rect *r = &rects[i];

            if (r->width == 0 || r->height == 0 || !inside(r->x, r->y, r->width, r->height) ||
                r->y + r->height > fb0->shadow_size / fb0->mode.pitch)
                return -EINVAL;
        }
        fb_upload(fb0, rects, n);
    }

    return 0;
}

static int fb_ioctl(struct file *f, unsigned long request, unsigned long arg)
{
    void *user = (void *) arg;
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    struct fb_modeinfo info;
    struct fb_fillrect fill;
    struct fb_copyarea copy;
    struct fb_upload up;
    struct fb_mode m;
    int err;

    /* A reader may look, only a writer may change what is on the screen */
    if ((f->flags & O_ACCMODE) == O_RDONLY &&
        (request == FBIOPUT_VSCREENINFO || request == FBIOPAN_DISPLAY || request == FBIO_ACCEL ||
         request == FBIO_FILLRECT || request == FBIO_COPYAREA || request == FBIO_UPLOAD))
        return -EACCES;
    switch (request) {
    case FBIOGET_VSCREENINFO:
        get_var(&fb0->mode, fb0->yoffset, &var);
        add_timing(&var);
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
        add_timing(&var);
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
    case FBIO_ACCEL:
        /* A card that is stuck may take the whole machine with it */
        if (!is_root())
            return -EPERM;
        if (arg == FB_ACCEL_IF_TESTED && !fb0->accel_tested)
            return -ENODEV;
        return set_accel(fb0, arg != 0);
    case FBIO_UPLOAD:
        if (copy_from_user(&up, user, sizeof(up)))
            return -EFAULT;
        return upload(&up);
    case FBIO_FILLRECT:
        if (copy_from_user(&fill, user, sizeof(fill)))
            return -EFAULT;
        if (!inside(fill.dx, fill.dy, fill.width, fill.height) || fill.rop != 0)
            return -EINVAL;
        if (fill.width > 0 && fill.height > 0)
            fb_fill(fb0, fill.dx, fill.dy, fill.width, fill.height, fill.color);
        return 0;
    case FBIO_COPYAREA:
        if (copy_from_user(&copy, user, sizeof(copy)))
            return -EFAULT;
        if (!inside(copy.dx, copy.dy, copy.width, copy.height) || !inside(copy.sx, copy.sy, copy.width, copy.height))
            return -EINVAL;
        if (copy.width > 0 && copy.height > 0)
            fb_copy(fb0, copy.sx, copy.sy, copy.dx, copy.dy, copy.width, copy.height);
        return 0;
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
