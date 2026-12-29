/*
 * Any card whose BIOS has the VESA BIOS Extensions, 2.0 or later: the BIOS
 * lists and sets the modes (arch/bios.c), the pixels are written straight to
 * its linear frame buffer. No acceleration and no panning, but no knowledge
 * of the card either. (VBE Core Functions Standard 3.0)
 */

#include <drivers/video/fb.h>
#include <arch/bios.h>
#include <include/asm.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <libs/print.h>
#include <libs/string.h>
#include <butos/errno.h>

#define VBE_GET_INFO        0x4F00
#define VBE_GET_MODE_INFO   0x4F01
#define VBE_SET_MODE        0x4F02
#define VBE_DDC             0x4F15
#define VBE_DDC_READ_EDID   1
#define VBE_OK              0x004F
#define VBE_USE_LFB         0x4000

#define MODE_SUPPORTED      0x0001
#define MODE_COLOR          0x0008
#define MODE_GRAPHICS       0x0010
#define MODE_LFB            0x0080
#define MODE_USABLE         (MODE_SUPPORTED | MODE_COLOR | MODE_GRAPHICS | MODE_LFB)

#define MODEL_PACKED        4
#define MODEL_DIRECT        6

#define MAX_BIOS_MODES      256
#define MAX_MODES           96

struct vbe_info {
    char signature[4];              /* "VBE2" asks for the 2.0 fields, "VESA" is returned */
    uint16_t version;
    uint16_t oem_offset, oem_segment;
    uint32_t capabilities;
    uint16_t modes_offset, modes_segment;
    uint16_t memory_64k;
    uint8_t reserved[492];
} __packed;

struct vbe_mode_info {
    uint16_t attributes;
    uint8_t win_a, win_b;
    uint16_t granularity, win_size, win_a_segment, win_b_segment;
    uint32_t win_function;
    uint16_t pitch;
    /* 1.2 */
    uint16_t xres, yres;
    uint8_t char_width, char_height, planes, bpp, banks, model, bank_size, pages, reserved0;
    uint8_t red_size, red_pos, green_size, green_pos, blue_size, blue_pos, rsvd_size, rsvd_pos;
    uint8_t direct_color;
    /* 2.0 */
    uint32_t lfb_phys;
    uint32_t reserved1;
    uint16_t reserved2;
    /* 3.0: the linear modes may have their own */
    uint16_t lin_pitch;
    uint8_t banked_pages, lin_pages;
    uint8_t lin_red_size, lin_red_pos, lin_green_size, lin_green_pos, lin_blue_size, lin_blue_pos,
            lin_rsvd_size, lin_rsvd_pos;
    uint32_t max_clock;
    uint8_t reserved3[190];
} __packed;

static struct {
    uint16_t number;
    struct fb_mode mode;
} modes[MAX_MODES];
static uint32_t nmodes;

static int vbe_call(struct bios_regs *r)
{
    r->es = bios_buffer_segment();
    r->edi = 0;
    bios_int(0x10, r);

    return (r->eax & 0xFFFF) == VBE_OK ? 0 : -EIO;
}

static struct fb_bitfield channel(uint8_t pos, uint8_t size)
{
    return (struct fb_bitfield) { pos, size, 0 };
}

/* Adds a mode of the BIOS if it's usable. *phys: where the frame buffer is, the same for all */
static void add_mode(uint16_t number, uint16_t version, size_t memory, uint32_t *phys)
{
    struct vbe_mode_info *info = bios_buffer();
    struct bios_regs r = { .eax = VBE_GET_MODE_INFO, .ecx = number };
    struct fb_mode m;

    memset(info, 0, sizeof(*info));
    if (vbe_call(&r) || (info->attributes & MODE_USABLE) != MODE_USABLE || info->planes != 1)
        return;
    if (info->model != MODEL_DIRECT && info->model != MODEL_PACKED)
        return;
    if (info->bpp != 15 && info->bpp != 16 && info->bpp != 24 && info->bpp != 32)
        return;

    memset(&m, 0, sizeof(m));
    m.xres = info->xres;
    m.yres = m.yres_virtual = info->yres;
    m.bpp = info->bpp;
    m.pitch = info->pitch;
    if (version >= 0x300 && info->lin_pitch != 0) {
        m.pitch = info->lin_pitch;
        m.red = channel(info->lin_red_pos, info->lin_red_size);
        m.green = channel(info->lin_green_pos, info->lin_green_size);
        m.blue = channel(info->lin_blue_pos, info->lin_blue_size);
    }
    if (m.red.length == 0) {
        m.red = channel(info->red_pos, info->red_size);
        m.green = channel(info->green_pos, info->green_size);
        m.blue = channel(info->blue_pos, info->blue_size);
    }
    /* Packed pixel modes may leave the channels out */
    if (m.red.length == 0 || m.green.length == 0 || m.blue.length == 0)
        fb_set_channels(&m);
    else if (m.bpp == 16 && m.green.length == 5)
        m.bpp = 15;

    if (m.xres == 0 || m.yres == 0 || m.pitch < m.xres * ((m.bpp + 7) / 8) || m.pitch * m.yres > memory)
        return;
    if (info->lfb_phys == 0 || (info->lfb_phys & (PAGE_SIZE - 1)) || (*phys != 0 && info->lfb_phys != *phys))
        return;
    /* The BIOS may list a mode twice */
    for (uint32_t i = 0; i < nmodes; i++)
        if (modes[i].mode.xres == m.xres && modes[i].mode.yres == m.yres && modes[i].mode.bpp == m.bpp)
            return;
    *phys = info->lfb_phys;
    modes[nmodes].number = number;
    modes[nmodes++].mode = m;
}

static int vbe_get_mode(struct fb *fb, uint32_t index, struct fb_mode *m)
{
    (void) fb;
    if (index >= nmodes)
        return -EINVAL;
    *m = modes[index].mode;

    return 0;
}

static int lookup(const struct fb_mode *m)
{
    int best = -1;

    for (uint32_t i = 0; i < nmodes; i++) {
        const struct fb_mode *c = &modes[i].mode;

        if (c->xres != m->xres || c->yres != m->yres || (m->bpp != 0 && c->bpp != m->bpp))
            continue;
        if (best < 0 || c->bpp > modes[best].mode.bpp)
            best = (int) i;
    }

    return best;
}

static int vbe_find_mode(struct fb *fb, struct fb_mode *m)
{
    int i = lookup(m);

    (void) fb;
    if (i < 0)
        return -EINVAL;
    *m = modes[i].mode;

    return 0;
}

static int vbe_set_mode(struct fb *fb, const struct fb_mode *m)
{
    int i = lookup(m);
    struct bios_regs r = { .eax = VBE_SET_MODE };

    (void) fb;
    if (i < 0)
        return -EINVAL;
    r.ebx = modes[i].number | VBE_USE_LFB;

    return vbe_call(&r);
}

static const struct fb_ops vbe_ops = {
    .get_mode = vbe_get_mode,
    .find_mode = vbe_find_mode,
    .set_mode = vbe_set_mode,
};

/* The preferred timings of the monitor, from its EDID (VESA E-EDID 1.3, block 0) */
static void read_edid(struct fb_timing *t)
{
    static const uint8_t header[8] = { 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0 };
    const uint8_t *edid = bios_buffer(), *d = edid + 54;
    struct bios_regs r = { .eax = VBE_DDC, .ebx = VBE_DDC_READ_EDID };
    uint8_t sum = 0;

    memset(bios_buffer(), 0, 128);
    if (vbe_call(&r) || memcmp(edid, header, sizeof(header)))
        return;
    for (int i = 0; i < 128; i++)
        sum = (uint8_t) (sum + edid[i]);
    /* The first detailed timing; not one that is interlaced */
    if (sum != 0 || (d[0] | d[1]) == 0 || (d[17] & 0x80))
        return;
    t->khz = (d[0] | (uint32_t) d[1] << 8) * 10;
    t->xres = d[2] | (d[4] & 0xF0u) << 4;
    t->xtotal = t->xres + (d[3] | (d[4] & 0x0Fu) << 8);
    t->yres = d[5] | (d[7] & 0xF0u) << 4;
    t->ytotal = t->yres + (d[6] | (d[7] & 0x0Fu) << 8);
}

int vbe_probe(struct fb *fb)
{
    /* The list may be in the buffer, which the next calls overwrite */
    static uint16_t numbers[MAX_BIOS_MODES];
    struct vbe_info *info = bios_buffer();
    struct bios_regs r = { .eax = VBE_GET_INFO };
    const uint16_t *list;
    size_t memory, n = 0;
    uint16_t version;
    uint32_t phys = 0;

    memset(info, 0, sizeof(*info));
    memcpy(info->signature, "VBE2", 4);
    if (vbe_call(&r) || memcmp(info->signature, "VESA", 4) || info->version < 0x200)
        return 0;
    version = info->version;
    memory = MIN((size_t) info->memory_64k << 16, FB_MAX_MEMORY);
    list = bios_far_ptr(info->modes_segment, info->modes_offset);
    while (n < MAX_BIOS_MODES && list[n] != 0xFFFF) {
        numbers[n] = list[n];
        n++;
    }

    nmodes = 0;
    for (size_t i = 0; i < n && nmodes < MAX_MODES; i++)
        add_mode(numbers[i], version, memory, &phys);
    if (nmodes == 0) {
        printk("vbe: VBE %x.%x without usable modes\n", version >> 8, version & 0xFF);
        return 0;
    }

    read_edid(&fb->panel);
    fb->name = "vesa";
    fb->ops = &vbe_ops;
    fb->phys = phys;
    fb->size = memory;
    fb->mem = vmm_map_wc(phys, memory);

    return fb->mem != NULL;
}
