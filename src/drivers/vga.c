#include <drivers/vga.h>
#include <drivers/vt.h>
#include <include/asm.h>

#define MISC_OUTPUT_READ    0x3CC
#define CRTC_ADDR(ioas)     ((ioas) ? 0x3D4 : 0x3B4)
#define CRTC_DATA(ioas)     ((ioas) ? 0x3D5 : 0x3B5)
#define INPUT_STATUS_1      0x3DA
#define ATTR_ADDR           0x3C0
#define ATTR_READ           0x3C1

#define CURSOR_START        0x0A
#define CURSOR_END          0x0B
#define CURSOR_DISABLE      0x20
#define CURSOR_HIGH         0x0E
#define CURSOR_LOW          0x0F
#define ATTR_MODE           0x10
#define ATTR_BLINK          0x08
#define ATTR_PAS            0x20

static uint8_t ioas;

static void crtc_write(uint8_t reg, uint8_t value)
{
    outb(CRTC_ADDR(ioas), reg);
    outb(CRTC_DATA(ioas), value);
}

static uint8_t crtc_read(uint8_t reg)
{
    outb(CRTC_ADDR(ioas), reg);
    return inb(CRTC_DATA(ioas));
}

void vga_open(void)
{
    uint8_t mode;

    ioas = inb(MISC_OUTPUT_READ) & 1;
    /* Underline-like cursor on scan lines 13-14 */
    crtc_write(CURSOR_START, (crtc_read(CURSOR_START) & 0xC0) | 13);
    crtc_write(CURSOR_END, (crtc_read(CURSOR_END) & 0xE0) | 14);

    /* Attribute bit 7 is a bright background instead of blinking */
    inb(INPUT_STATUS_1);
    outb(ATTR_ADDR, ATTR_MODE | ATTR_PAS);
    mode = inb(ATTR_READ);
    outb(ATTR_ADDR, (uint8_t) (mode & ~ATTR_BLINK));
}

static void vga_cursor_move(int x, int y)
{
    uint16_t pos = (uint16_t) (y * VGA_COLS + x);

    crtc_write(CURSOR_LOW, (uint8_t) (pos & 0xFF));
    crtc_write(CURSOR_HIGH, (uint8_t) (pos >> 8));
}

static void vga_cursor_show(int visible)
{
    uint8_t start = crtc_read(CURSOR_START);

    crtc_write(CURSOR_START, visible ? (uint8_t) (start & ~CURSOR_DISABLE) : (uint8_t) (start | CURSOR_DISABLE));
}

static void vga_draw(int x, int y, int n, const uint16_t *cells)
{
    volatile uint16_t *out = VGA_TEXT + y * VGA_COLS + x;

    for (int i = 0; i < n; i++)
        out[i] = cells[i];
}

static void vga_cursor(int x, int y, int visible, uint16_t cell)
{
    (void) cell;
    vga_cursor_move(x, y);
    vga_cursor_show(visible);
}

static void vga_clear(void)
{
}

const struct vt_display vga_display = {
    .cols = VGA_COLS, .rows = VGA_ROWS, .draw = vga_draw, .cursor = vga_cursor, .clear = vga_clear,
};
