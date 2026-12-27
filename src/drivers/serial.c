#include <drivers/serial.h>
#include <drivers/console.h>
#include <arch/idt.h>
#include <include/asm.h>

#define DATA        0
#define INT_ENABLE  1
#define FIFO_CTRL   2
#define LINE_CTRL   3
#define MODEM_CTRL  4
#define LINE_STATUS 5

#define LSR_DATA_READY  0x01
#define LSR_THR_EMPTY   0x20

static int serial_ok = 0;

int serial_init(void)
{
    const uint16_t port = SERIAL_COM1;

    outb(port + INT_ENABLE, 0x00);
    outb(port + LINE_CTRL, 0x80);       /* DLAB on: divisor 1 = 115200 baud */
    outb(port + DATA, 0x01);
    outb(port + INT_ENABLE, 0x00);
    outb(port + LINE_CTRL, 0x03);       /* 8N1, DLAB off */
    outb(port + FIFO_CTRL, 0xC7);       /* FIFO on, cleared, 14 byte threshold */
    outb(port + MODEM_CTRL, 0x1E);      /* loopback test */
    outb(port + DATA, 0xAE);
    if (inb(port + DATA) != 0xAE)
        return -1;
    outb(port + MODEM_CTRL, 0x0F);      /* normal mode, OUT2 enables the IRQ line */
    serial_ok = 1;

    return 0;
}

int serial_present(void)
{
    return serial_ok;
}

static void serial_out(char c)
{
    int spin = 100000;

    while (!(inb(SERIAL_COM1 + LINE_STATUS) & LSR_THR_EMPTY) && --spin)
        ;
    outb(SERIAL_COM1 + DATA, (uint8_t) c);
}

void serial_putc(char c)
{
    if (!serial_ok)
        return;
    if (c == '\n')
        serial_out('\r');
    serial_out(c);
}

void serial_write(const char *buf, size_t n)
{
    if (!serial_ok)
        return;
    for (size_t i = 0; i < n; i++)
        serial_out(buf[i]);
}

int serial_getc(void)
{
    if (!serial_ok || !(inb(SERIAL_COM1 + LINE_STATUS) & LSR_DATA_READY))
        return -1;

    return inb(SERIAL_COM1 + DATA);
}

/* COM1 (IRQ 4): received bytes go to a terminal as they are */
static void serial_handler(struct trapframe *tf)
{
    int c;

    (void) tf;
    while ((c = serial_getc()) >= 0)
        console_serial_input((char) c);
}

void serial_enable_input(void)
{
    if (!serial_ok)
        return;
    irq_set_handler(4, serial_handler);
    /* Interrupt on received data */
    outb(SERIAL_COM1 + INT_ENABLE, 0x01);
}
