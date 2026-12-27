#include <drivers/console.h>
#include <drivers/tty.h>
#include <drivers/vt.h>
#include <drivers/vga.h>
#include <drivers/serial.h>
#include <arch/cpu.h>
#include <libs/string.h>

static void console_output(struct tty *t, const char *buf, size_t n)
{
    (void) t;
    vt_write(buf, n);
    serial_write(buf, n);
}

static void serial_output(struct tty *t, const char *buf, size_t n)
{
    (void) t;
    serial_write(buf, n);
}

/* Answers of the terminal emulator (cursor position reports) are typed input */
static void vt_reply(const char *s)
{
    while (*s)
        tty_input(&tty_console, *s++);
}

void console_init(void)
{
    tty_init(&tty_console, "console", console_output, VGA_ROWS, VGA_COLS);
    tty_console.rdev = (5 << 8) | 1;
    tty_init(&tty_serial, "ttyS0", serial_output, 24, 80);
    tty_serial.rdev = (4 << 8) | 64;
    vga_open();
    vt_init(&vga_display);
    vt_set_reply(vt_reply);
}

void console_set_display(const struct vt_display *d, int width, int height)
{
    struct winsize ws;
    int cols, rows;

    vt_set_display(d);
    vt_get_size(&cols, &rows);
    ws.ws_row = (uint16_t) rows;
    ws.ws_col = (uint16_t) cols;
    ws.ws_xpixel = (uint16_t) width;
    ws.ws_ypixel = (uint16_t) height;
    tty_set_size(&tty_console, &ws);
}

void console_set_graphics(int on)
{
    uint32_t flags = irq_save();

    vt_suspend(on != 0);
    irq_restore(flags);
}

int console_graphics(void)
{
    return vt_suspended();
}

void console_putc(uint8_t color, char c)
{
    vt_kputc(color, c);
    if (c == '\n')
        serial_write("\r", 1);
    serial_write(&c, 1);
}

void console_input(char c)
{
    tty_input(&tty_console, c);
}

void console_serial_input(char c)
{
    tty_input(tty_serial.opens > 0 ? &tty_serial : &tty_console, c);
}
