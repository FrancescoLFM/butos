#include <drivers/video/fbcon.h>
#include <drivers/video/fb.h>
#include <drivers/console.h>
#include <drivers/vt.h>
#include <arch/bios.h>
#include <libs/string.h>

#define GLYPH_W         8
#define GLYPH_H         16
/* Scan lines of the cursor in a cell */
#define CURSOR_FIRST    13
#define CURSOR_LAST     14

#define BIOS_GET_FONT   0x1130
#define FONT_8X16       0x0600      /* BH */

static uint8_t font[256][GLYPH_H];
static int have_font;

/* The colors of the VGA text mode, 0xRRGGBB (bit 0 blue, 1 green, 2 red, 3 bright) */
static const uint32_t palette[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};

static struct fb *con;
static uint32_t pixels[16];         /* the palette in the format of the mode */
static uint32_t pixel_size;

void fbcon_load_font(void)
{
    struct bios_regs r = { .eax = BIOS_GET_FONT, .ebx = FONT_8X16 };
    const uint8_t *rom;

    bios_int(0x10, &r);
    /* Without a video BIOS the registers come back as they were */
    if (r.es == 0 && (r.ebp & 0xFFFF) == 0)
        return;
    rom = bios_far_ptr(r.es, (uint16_t) r.ebp);
    memcpy(font, rom, sizeof(font));
    for (int i = 0; i < GLYPH_H; i++) {
        if (font[' '][i] != 0)
            return;
        have_font |= font['A'][i];
    }
}

static uint32_t scale(uint32_t value8, const struct fb_bitfield *f)
{
    return (f->length < 8 ? value8 >> (8 - f->length) : value8 << (f->length - 8)) << f->offset;
}

static volatile uint8_t *cell_address(int x, int y)
{
    return con->mem + (uint32_t) y * GLYPH_H * con->mode.pitch + (uint32_t) x * GLYPH_W * pixel_size;
}

static void draw_line(volatile uint8_t *p, uint8_t bits, uint32_t fg, uint32_t bg)
{
    if (pixel_size == 4) {
        volatile uint32_t *out = (volatile uint32_t *) p;

        for (int i = 0; i < GLYPH_W; i++, bits <<= 1)
            out[i] = (bits & 0x80) ? fg : bg;
    } else if (pixel_size == 2) {
        volatile uint16_t *out = (volatile uint16_t *) p;

        for (int i = 0; i < GLYPH_W; i++, bits <<= 1)
            out[i] = (uint16_t) ((bits & 0x80) ? fg : bg);
    } else {
        for (int i = 0; i < GLYPH_W; i++, bits <<= 1, p += 3) {
            uint32_t c = (bits & 0x80) ? fg : bg;

            p[0] = (uint8_t) c;
            p[1] = (uint8_t) (c >> 8);
            p[2] = (uint8_t) (c >> 16);
        }
    }
}

static void fbcon_draw(int x, int y, int n, const uint16_t *cells)
{
    for (; n > 0; n--, x++, cells++) {
        const uint8_t *glyph = font[*cells & 0xFF];
        uint32_t fg = pixels[(*cells >> 8) & 0xF], bg = pixels[*cells >> 12];
        volatile uint8_t *p = cell_address(x, y);

        for (int i = 0; i < GLYPH_H; i++, p += con->mode.pitch)
            draw_line(p, glyph[i], fg, bg);
    }
}

static void fbcon_cursor(int x, int y, int visible, uint16_t cell)
{
    uint32_t fg = pixels[(cell >> 8) & 0xF];
    volatile uint8_t *p;

    if (!visible)
        return;                     /* vt.c redraws the cell the cursor leaves */
    p = cell_address(x, y) + CURSOR_FIRST * con->mode.pitch;
    for (int i = CURSOR_FIRST; i <= CURSOR_LAST; i++, p += con->mode.pitch)
        draw_line(p, 0xFF, fg, fg);
}

/* A program drew on the screen: black again, also outside of the cells */
static void fbcon_clear(void)
{
    fb_fill(con, 0, 0, con->mode.xres, con->mode.yres, 0);
}

/* Only the card can read what is on the screen faster than it is drawn again */
static int fbcon_scroll(int first, int last, int n)
{
    uint32_t from = (uint32_t) (n > 0 ? first + n : first), to = (uint32_t) (n > 0 ? first : first - n);
    uint32_t height = (uint32_t) (last - first + 1 - (n > 0 ? n : -n));

    if (!con->accel_on)
        return -1;
    fb_copy(con, 0, from * GLYPH_H, 0, to * GLYPH_H, con->mode.xres / GLYPH_W * GLYPH_W, height * GLYPH_H);

    return 0;
}

void fbcon_mode_changed(struct fb *fb)
{
    static struct vt_display display = {
        .draw = fbcon_draw, .cursor = fbcon_cursor, .clear = fbcon_clear, .scroll = fbcon_scroll,
        .soft_cursor = 1,
    };
    const struct fb_mode *m = &fb->mode;

    if (!have_font)
        return;
    con = fb;
    pixel_size = (m->bpp + 7) / 8;
    for (int i = 0; i < 16; i++)
        pixels[i] = scale(palette[i] >> 16, &m->red) | scale((palette[i] >> 8) & 0xFF, &m->green) |
                    scale(palette[i] & 0xFF, &m->blue);
    display.cols = (int) (m->xres / GLYPH_W);
    display.rows = (int) (m->yres / GLYPH_H);
    console_set_display(&display, (int) m->xres, (int) m->yres);
}
