#include <drivers/input/ps2.h>
#include <arch/cpu.h>
#include <arch/idt.h>
#include <include/asm.h>
#include <butos/errno.h>

#define DATA_PORT       0x60
#define STATUS_PORT     0x64    /* read */
#define COMMAND_PORT    0x64    /* write */

#define STATUS_OUTPUT   BIT(0)  /* a byte to read */
#define STATUS_INPUT    BIT(1)  /* the last one written is still there */
#define STATUS_AUX      BIT(5)  /* the byte to read comes from the mouse */

#define CMD_READ_CONFIG     0x20
#define CMD_WRITE_CONFIG    0x60
#define CMD_DISABLE_AUX     0xA7
#define CMD_ENABLE_AUX      0xA8
#define CMD_DISABLE_KBD     0xAD
#define CMD_ENABLE_KBD      0xAE
#define CMD_TO_AUX          0xD4

#define CONFIG_KBD_IRQ      BIT(0)
#define CONFIG_AUX_IRQ      BIT(1)
#define CONFIG_KBD_OFF      BIT(4)
#define CONFIG_AUX_OFF      BIT(5)
#define CONFIG_TRANSLATE    BIT(6)  /* scan code set 1 for us */

#define ACK                 0xFA

/* Reads of the status port take about a microsecond on a real machine */
#define TIMEOUT             50000

static int wait_writable(void)
{
    for (int i = 0; i < TIMEOUT; i++) {
        if (!(inb(STATUS_PORT) & STATUS_INPUT))
            return 0;
        io_delay();
    }

    return -EIO;
}

static int command(uint8_t cmd)
{
    if (wait_writable())
        return -EIO;
    outb(COMMAND_PORT, cmd);

    return 0;
}

static int write_data(uint8_t byte)
{
    if (wait_writable())
        return -EIO;
    outb(DATA_PORT, byte);

    return 0;
}

static void dispatch(uint8_t status, uint8_t byte)
{
    if (status & STATUS_AUX)
        mouse_byte(byte);
    else
        keyboard_scancode(byte);
}

/* Next byte of the mouse (aux) or of the keyboard; those of the other one are not lost */
static int read_data(int aux, int early)
{
    for (int i = 0; i < TIMEOUT; i++) {
        uint8_t status = inb(STATUS_PORT);

        if (status & STATUS_OUTPUT) {
            uint8_t byte = inb(DATA_PORT);

            if (!!(status & STATUS_AUX) == aux)
                return byte;
            if (!early)
                dispatch(status, byte);
        }
        io_delay();
    }

    return -EIO;
}

int ps2_mouse_write(uint8_t byte)
{
    if (command(CMD_TO_AUX) || write_data(byte))
        return -EIO;

    return read_data(1, 1) == ACK ? 0 : -EIO;
}

int ps2_mouse_read(void)
{
    return read_data(1, 1);
}

int ps2_keyboard_write(uint8_t byte)
{
    uint32_t flags = irq_save();
    int answer = -EIO;

    if (!write_data(byte)) {
        /* Keys pressed meanwhile come first */
        while ((answer = read_data(0, 0)) >= 0 && answer != ACK && answer != 0xFE)
            keyboard_scancode((uint8_t) answer);
    }
    irq_restore(flags);

    return answer == ACK ? 0 : -EIO;
}

/* Both lines: whichever device interrupted, everything there is gets read */
static void ps2_handler(struct trapframe *tf)
{
    uint8_t status;

    (void) tf;
    while ((status = inb(STATUS_PORT)) & STATUS_OUTPUT)
        dispatch(status, inb(DATA_PORT));
}

static void drain(void)
{
    for (int i = 0; i < 64 && (inb(STATUS_PORT) & STATUS_OUTPUT); i++) {
        inb(DATA_PORT);
        io_delay();
    }
}

int ps2_present(void)
{
    /* What nobody answering looks like */
    return inb(STATUS_PORT) != 0xFF;
}

void ps2_init(void)
{
    int config, mouse = 0;

    command(CMD_DISABLE_KBD);
    command(CMD_DISABLE_AUX);
    /* Whatever the controller buffered during boot */
    drain();
    command(CMD_READ_CONFIG);
    config = read_data(0, 1);
    if (config < 0)
        config = CONFIG_TRANSLATE;
    config &= ~(CONFIG_KBD_OFF | CONFIG_KBD_IRQ | CONFIG_AUX_IRQ);

    /* With a single port the clock of the second one doesn't start */
    command(CMD_ENABLE_AUX);
    command(CMD_WRITE_CONFIG);
    write_data((uint8_t) (config & ~CONFIG_AUX_OFF));
    mouse = !mouse_probe();

    config = mouse ? (config | CONFIG_AUX_IRQ) & ~CONFIG_AUX_OFF : config | CONFIG_AUX_OFF;
    command(CMD_WRITE_CONFIG);
    write_data((uint8_t) (config | CONFIG_KBD_IRQ | CONFIG_TRANSLATE));
    command(CMD_ENABLE_KBD);
    if (!mouse)
        command(CMD_DISABLE_AUX);
    wait_writable();

    irq_set_handler(1, ps2_handler);
    if (mouse)
        irq_set_handler(12, ps2_handler);
}
