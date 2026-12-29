/*
 * The "DISPI" interface of the Bochs VGA, also of QEMU's std VGA (-vga std)
 * and bochs-display and of the VirtualBox adapter: a handful of 16-bit
 * registers, in I/O space or in BAR 2 (QEMU's docs/specs/standard-vga.rst).
 */

#include <drivers/video/fb.h>
#include <drivers/pci.h>
#include <include/asm.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <butos/errno.h>

#define DISPI_INDEX_PORT    0x01CE
#define DISPI_DATA_PORT     0x01CF
/* Offsets in BAR 2 */
#define MMIO_EDID           0x0000      /* zeros if there is none */
#define MMIO_VGA_PORTS      0x0400      /* ports 0x3C0-0x3DF */
#define MMIO_DISPI          0x0500
#define MMIO_SIZE           0x1000

enum {
    DISPI_ID, DISPI_XRES, DISPI_YRES, DISPI_BPP, DISPI_ENABLE, DISPI_BANK,
    DISPI_VIRT_WIDTH, DISPI_VIRT_HEIGHT, DISPI_X_OFFSET, DISPI_Y_OFFSET, DISPI_MEMORY_64K,
};

#define DISPI_ID_MASK       0xFFF0
#define DISPI_ID_BASE       0xB0C0
#define DISPI_ID_LFB        0xB0C2      /* the first with a linear frame buffer and 32 bpp */
#define DISPI_ID_MEMORY     0xB0C5      /* the first with DISPI_MEMORY_64K */
#define DISPI_ENABLED       0x01
#define DISPI_GETCAPS       0x02
#define DISPI_LFB_ENABLED   0x40

#define ATTR_PORT           0x3C0
#define ATTR_UNBLANK        0x20

static volatile uint8_t *mmio;          /* BAR 2, NULL: I/O ports */
static uint32_t max_xres, max_yres;

/* The card takes any size: these are only the ones to choose from */
static const struct { uint16_t xres, yres; } sizes[] = {
    { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 720 }, { 1280, 800 }, { 1280, 1024 },
    { 1366, 768 }, { 1440, 900 }, { 1600, 900 }, { 1680, 1050 }, { 1920, 1080 }, { 1920, 1200 },
    { 2560, 1440 },
};
static const uint8_t depths[] = { 32, 24, 16 };

static void dispi_write(int reg, uint32_t value)
{
    if (mmio != NULL) {
        *(volatile uint16_t *) (mmio + MMIO_DISPI + reg * 2) = (uint16_t) value;
    } else {
        outw(DISPI_INDEX_PORT, (uint16_t) reg);
        outw(DISPI_DATA_PORT, (uint16_t) value);
    }
}

static uint32_t dispi_read(int reg)
{
    if (mmio != NULL)
        return *(volatile uint16_t *) (mmio + MMIO_DISPI + reg * 2);
    outw(DISPI_INDEX_PORT, (uint16_t) reg);

    return inw(DISPI_DATA_PORT);
}

static int bochs_find_mode(struct fb *fb, struct fb_mode *m)
{
    if (m->bpp == 0)
        m->bpp = 32;
    if (m->bpp != 32 && m->bpp != 24 && m->bpp != 16 && m->bpp != 15)
        return -EINVAL;
    /* The card rounds the width down to 8 pixels */
    if (m->xres < 64 || m->yres < 64 || m->xres > max_xres || m->yres > max_yres || (m->xres & 7))
        return -EINVAL;
    m->pitch = m->xres * ((m->bpp + 7) / 8);
    if (m->pitch * m->yres > fb->size)
        return -EINVAL;
    m->yres_virtual = MIN(fb->size / m->pitch, (size_t) 0x7FFF);
    fb_set_channels(m);

    return 0;
}

static int bochs_get_mode(struct fb *fb, uint32_t index, struct fb_mode *m)
{
    for (size_t i = 0; i < ARR_SIZE(sizes); i++) {
        for (size_t d = 0; d < ARR_SIZE(depths); d++) {
            m->xres = sizes[i].xres;
            m->yres = sizes[i].yres;
            m->bpp = depths[d];
            if (!bochs_find_mode(fb, m) && index-- == 0)
                return 0;
        }
    }

    return -EINVAL;
}

static int bochs_set_mode(struct fb *fb, const struct fb_mode *m)
{
    (void) fb;
    dispi_write(DISPI_ENABLE, 0);
    dispi_write(DISPI_BANK, 0);
    dispi_write(DISPI_XRES, m->xres);
    dispi_write(DISPI_YRES, m->yres);
    dispi_write(DISPI_BPP, m->bpp);
    dispi_write(DISPI_VIRT_WIDTH, m->xres);
    dispi_write(DISPI_VIRT_HEIGHT, m->yres_virtual);
    dispi_write(DISPI_X_OFFSET, 0);
    dispi_write(DISPI_Y_OFFSET, 0);
    dispi_write(DISPI_ENABLE, DISPI_ENABLED | DISPI_LFB_ENABLED);

    /* The VGA side may have the screen blanked */
    if (mmio != NULL)
        mmio[MMIO_VGA_PORTS] = ATTR_UNBLANK;
    else
        outb(ATTR_PORT, ATTR_UNBLANK);

    return dispi_read(DISPI_XRES) == m->xres && dispi_read(DISPI_YRES) == m->yres &&
           dispi_read(DISPI_BPP) == m->bpp ? 0 : -EIO;
}

static int bochs_pan(struct fb *fb, uint32_t yoffset)
{
    (void) fb;
    dispi_write(DISPI_Y_OFFSET, yoffset);

    return 0;
}

static const struct fb_ops bochs_ops = {
    .get_mode = bochs_get_mode,
    .find_mode = bochs_find_mode,
    .set_mode = bochs_set_mode,
    .pan = bochs_pan,
};

/* QEMU describes a monitor of the size asked for with xres and yres (make run RES=...) */
static void read_edid(struct fb_timing *t)
{
    uint8_t edid[FB_EDID_SIZE];

    if (mmio == NULL)
        return;
    for (size_t i = 0; i < sizeof(edid); i++)
        edid[i] = mmio[MMIO_EDID + i];
    fb_parse_edid(edid, t);
}

static int bochs_attach(struct fb *fb, uint8_t bus, uint8_t dev)
{
    uint32_t bar0 = BAR0(bus, dev), bar2 = BAR2(bus, dev), id, size;

    if ((bar0 & 1) || (bar0 & ~0xFu) == 0)
        return 0;
    pci_enable(bus, dev, PCI_CMD_IO | PCI_CMD_MEM);
    mmio = NULL;
    if (!(bar2 & 1) && (bar2 & ~0xFu) != 0)
        mmio = vmm_map_mmio(bar2 & ~0xFu, MMIO_SIZE);
    id = dispi_read(DISPI_ID);
    if ((id & DISPI_ID_MASK) != DISPI_ID_BASE || id < DISPI_ID_LFB)
        return 0;

    size = pci_bar_size(bus, dev, BAR0_OFFSET);
    if (id >= DISPI_ID_MEMORY && dispi_read(DISPI_MEMORY_64K) != 0)
        size = MIN(size, dispi_read(DISPI_MEMORY_64K) << 16);
    dispi_write(DISPI_ENABLE, DISPI_GETCAPS);
    max_xres = dispi_read(DISPI_XRES);
    max_yres = dispi_read(DISPI_YRES);
    dispi_write(DISPI_ENABLE, 0);

    read_edid(&fb->panel);
    fb->name = "bochs";
    fb->ops = &bochs_ops;
    fb->phys = bar0 & ~0xFu;
    fb->size = MIN(ALIGN_DOWN(size, PAGE_SIZE), FB_MAX_MEMORY);
    fb->mem = vmm_map_wc(fb->phys, fb->size);

    return fb->mem != NULL;
}

int bochs_probe(struct fb *fb)
{
    for (uint8_t dev = 0; dev < 32; dev++) {
        struct pci_device_info info;

        pci_read_device_info(0, dev, &info);
        if ((info.vendor_id == 0x1234 && info.device_id == 0x1111) ||
            (info.vendor_id == 0x80EE && info.device_id == 0xBEEF))
            if (bochs_attach(fb, 0, dev))
                return 1;
    }

    return 0;
}
