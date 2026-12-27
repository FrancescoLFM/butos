#include <drivers/input/input.h>
#include <drivers/input/ps2.h>
#include <arch/pit.h>
#include <butos/errno.h>

/*
 * PS/2 mouse: packets of three bytes, four with the wheel (IntelliMouse) and
 * the two extra buttons (IntelliMouse Explorer).
 */

#define SET_RESOLUTION  0xE8
#define GET_ID          0xF2
#define SET_RATE        0xF3
#define ENABLE          0xF4
#define SET_DEFAULTS    0xF6

#define ID_WHEEL        3
#define ID_FIVE_BUTTONS 4

/* First byte of a packet */
#define LEFT            BIT(0)
#define RIGHT           BIT(1)
#define MIDDLE          BIT(2)
#define ALWAYS_SET      BIT(3)
#define X_NEGATIVE      BIT(4)
#define Y_NEGATIVE      BIT(5)
#define OVERFLOW        (BIT(6) | BIT(7))

static struct input_dev mouse = {
    .phys = "isa0060/serio1/input0",
    .all = &input_mouse,
    .id = { .bustype = BUS_I8042, .vendor = 2 },
};
static int id;
static uint8_t packet[4];
static unsigned filled;
static uint32_t last_byte;      /* ticks */

static int set_rate(uint8_t rate)
{
    return ps2_mouse_write(SET_RATE) || ps2_mouse_write(rate) ? -EIO : 0;
}

/* The three rates are the knock that turns a mouse with a wheel into one */
static int knock(uint8_t a, uint8_t b, uint8_t c)
{
    if (set_rate(a) || set_rate(b) || set_rate(c) || ps2_mouse_write(GET_ID))
        return -EIO;

    return ps2_mouse_read();
}

int mouse_probe(void)
{
    if (ps2_mouse_write(SET_DEFAULTS))
        return -EIO;
    id = knock(200, 100, 80);
    if (id == ID_WHEEL && knock(200, 200, 80) == ID_FIVE_BUTTONS)
        id = ID_FIVE_BUTTONS;
    if (id < 0)
        return -EIO;
    if (set_rate(100) || ps2_mouse_write(SET_RESOLUTION) || ps2_mouse_write(3) || ps2_mouse_write(ENABLE))
        return -EIO;

    mouse.name = id == ID_WHEEL || id == ID_FIVE_BUTTONS ? "PS/2 wheel mouse" : "PS/2 mouse";
    mouse.id.product = (unsigned short) id;
    input_set_bit(mouse.ev, EV_KEY);
    input_set_bit(mouse.ev, EV_REL);
    input_set_bit(mouse.key, BTN_LEFT);
    input_set_bit(mouse.key, BTN_RIGHT);
    input_set_bit(mouse.key, BTN_MIDDLE);
    input_set_bit(mouse.rel, REL_X);
    input_set_bit(mouse.rel, REL_Y);
    if (id == ID_WHEEL || id == ID_FIVE_BUTTONS)
        input_set_bit(mouse.rel, REL_WHEEL);
    if (id == ID_FIVE_BUTTONS) {
        input_set_bit(mouse.key, BTN_SIDE);
        input_set_bit(mouse.key, BTN_EXTRA);
    }
    input_register(&mouse);

    return 0;
}

/* Reports a button only when it changes: every packet has the state of them all */
static int button(unsigned code, int pressed)
{
    if (input_test_bit(mouse.key_down, code) == !!pressed)
        return 0;
    input_key(&mouse, code, pressed);

    return 1;
}

static int motion(unsigned code, int delta)
{
    if (delta == 0)
        return 0;
    input_event(&mouse, EV_REL, code, delta);

    return 1;
}

void mouse_byte(uint8_t byte)
{
    int changed = 0;

    /* After a pause it can only be the beginning of a packet */
    if (filled > 0 && ticks - last_byte > BUTOS_HZ / 5)
        filled = 0;
    last_byte = ticks;
    if (filled == 0 && !(byte & ALWAYS_SET))
        return;
    packet[filled++] = byte;
    if (filled < (id == ID_WHEEL || id == ID_FIVE_BUTTONS ? 4u : 3u))
        return;
    filled = 0;

    changed |= button(BTN_LEFT, packet[0] & LEFT);
    changed |= button(BTN_RIGHT, packet[0] & RIGHT);
    changed |= button(BTN_MIDDLE, packet[0] & MIDDLE);
    if (!(packet[0] & OVERFLOW)) {
        changed |= motion(REL_X, packet[1] - (packet[0] & X_NEGATIVE ? 256 : 0));
        /* Up is positive for the mouse, negative for everybody else */
        changed |= motion(REL_Y, (packet[0] & Y_NEGATIVE ? 256 : 0) - packet[2]);
    }
    if (id == ID_WHEEL) {
        changed |= motion(REL_WHEEL, -(int8_t) packet[3]);
    } else if (id == ID_FIVE_BUTTONS) {
        /* Four bits of wheel, with sign */
        changed |= motion(REL_WHEEL, -((int8_t) (packet[3] << 4) >> 4));
        changed |= button(BTN_SIDE, packet[3] & BIT(4));
        changed |= button(BTN_EXTRA, packet[3] & BIT(5));
    }
    if (changed)
        input_sync(&mouse);
}
