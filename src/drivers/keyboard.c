#include <libs/string.h>
#include <drivers/keyboard.h>
#include <drivers/console.h>
#include <drivers/input/input.h>
#include <drivers/input/ps2.h>
#include <drivers/keymaps.h>

#ifndef KEYMAP_DEFAULT
#define KEYMAP_DEFAULT  "it"
#endif

static const struct keymap *current_keymap = &keymaps[0];

/* Modifier state: the table a key reads from depends on what is held right now */
static int shift_held = 0;      /* bit 0 left shift, bit 1 right shift */
static int altgr_held = 0;
static int caps_lock = 0;
/* Either control key is held (bits as above): letters become control characters (Ctrl+D is 0x04) */
static int control_held = 0;
/* Left Alt: the key is sent after an ESC */
static int alt_held = 0;

int keyboard_set_layout(const char *name)
{
    for (size_t i = 0; i < ARR_SIZE(keymaps); i++) {
        if (strcmp(keymaps[i].name, name) == 0) {
            current_keymap = &keymaps[i];
            return 0;
        }
    }

    return 1;
}

const char *keyboard_layout(void)
{
    return current_keymap->name;
}

void keyboard_list_layouts(char *buf, size_t size)
{
    size_t len = 0;

    memset(buf, 0, size);
    for (size_t i = 0; i < ARR_SIZE(keymaps); i++) {
        size_t n = strlen(keymaps[i].name);

        if (len + n + 2 > size)
            break;
        if (len)
            buf[len++] = ' ';
        memcpy(buf + len, keymaps[i].name, n);
        len += n;
    }
}

static void send(const char *seq)
{
    while (*seq)
        console_input(*seq++);
}

/* What the terminal gets for the keys that aren't in the layout: xterm sequences */
static const char *key_sequence(unsigned code)
{
    switch (code) {
    case KEY_F1:        return "\033OP";
    case KEY_F2:        return "\033OQ";
    case KEY_F3:        return "\033OR";
    case KEY_F4:        return "\033OS";
    case KEY_F5:        return "\033[15~";
    case KEY_F6:        return "\033[17~";
    case KEY_F7:        return "\033[18~";
    case KEY_F8:        return "\033[19~";
    case KEY_F9:        return "\033[20~";
    case KEY_F10:       return "\033[21~";
    case KEY_F11:       return "\033[23~";
    case KEY_F12:       return "\033[24~";
    case KEY_UP:        return "\033[A";
    case KEY_DOWN:      return "\033[B";
    case KEY_RIGHT:     return "\033[C";
    case KEY_LEFT:      return "\033[D";
    case KEY_HOME:      return "\033[H";
    case KEY_END:       return "\033[F";
    case KEY_INSERT:    return "\033[2~";
    case KEY_DELETE:    return "\033[3~";
    case KEY_PAGEUP:    return "\033[5~";
    case KEY_PAGEDOWN:  return "\033[6~";
    case KEY_KPENTER:   return "\r";
    case KEY_KPSLASH:   return "/";
    default:            return NULL;
    }
}

/* ---- PS/2 keyboard: scan codes, set 1 ---- */

#define EXTENDED_SCANCODE   0xE0
#define PAUSE_SCANCODE      0xE1    /* E1 1D 45, then E1 9D C5 at once */
#define RELEASED_KEY        BIT(7)

/* Codes of the extended keys; the others have the number of their scan code */
static const uint8_t extended_codes[128] = {
    [0x1C] = KEY_KPENTER, [0x1D] = KEY_RIGHTCTRL, [0x20] = KEY_MUTE, [0x2E] = KEY_VOLUMEDOWN,
    [0x30] = KEY_VOLUMEUP, [0x35] = KEY_KPSLASH, [0x37] = KEY_SYSRQ, [0x38] = KEY_RIGHTALT,
    [0x46] = KEY_PAUSE, [0x47] = KEY_HOME, [0x48] = KEY_UP, [0x49] = KEY_PAGEUP, [0x4B] = KEY_LEFT,
    [0x4D] = KEY_RIGHT, [0x4F] = KEY_END, [0x50] = KEY_DOWN, [0x51] = KEY_PAGEDOWN,
    [0x52] = KEY_INSERT, [0x53] = KEY_DELETE, [0x5B] = KEY_LEFTMETA, [0x5C] = KEY_RIGHTMETA,
    [0x5D] = KEY_COMPOSE, [0x5E] = KEY_POWER,
};

static void set_leds(struct input_dev *dev)
{
    /* The keyboard has them in another order */
    uint8_t leds = 0;

    if (dev->led_on & BIT(LED_SCROLLL))
        leds |= BIT(0);
    if (dev->led_on & BIT(LED_NUML))
        leds |= BIT(1);
    if (dev->led_on & BIT(LED_CAPSL))
        leds |= BIT(2);
    if (!ps2_keyboard_write(0xED))
        ps2_keyboard_write(leds);
}

static struct input_dev ps2_keyboard = {
    .name = "PS/2 keyboard",
    .phys = "isa0060/serio0/input0",
    .all = &input_keyboard,
    .id = { .bustype = BUS_I8042, .vendor = 1, .product = 1 },
    .set_leds = set_leds,
};

void keyboard_scancode(uint8_t scan)
{
    static uint8_t pause_bytes, extended;
    int pressed = !(scan & RELEASED_KEY);
    unsigned code = scan & (uint8_t) ~RELEASED_KEY;

    if (scan == PAUSE_SCANCODE) {
        pause_bytes = 2;
    } else if (pause_bytes > 0) {
        if (--pause_bytes == 0)
            keyboard_key(&ps2_keyboard, KEY_PAUSE, pressed);
    } else if (scan == EXTENDED_SCANCODE) {
        extended = 1;
    } else {
        if (extended)
            code = extended_codes[code];
        extended = 0;
        if (code != 0)
            keyboard_key(&ps2_keyboard, code, pressed);
    }
}

/* ---- every keyboard ---- */

void keyboard_describe(struct input_dev *dev)
{
    input_set_bit(dev->ev, EV_KEY);
    input_set_bit(dev->ev, EV_LED);
    input_set_bit(dev->ev, EV_REP);
    for (unsigned code = KEY_ESC; code <= KEY_F12; code++)
        if (code != KEY_KPDOT + 1)
            input_set_bit(dev->key, code);
    for (size_t i = 0; i < ARR_SIZE(extended_codes); i++)
        if (extended_codes[i])
            input_set_bit(dev->key, extended_codes[i]);
    input_set_bit(dev->led, LED_NUML);
    input_set_bit(dev->led, LED_CAPSL);
    input_set_bit(dev->led, LED_SCROLLL);
}

/* Whether the layout is for a keyboard that swaps the two keys (see "it-mac") */
static int swapped_iso_keys(void)
{
    size_t n = strlen(current_keymap->name);

    return n > 4 && !strcmp(current_keymap->name + n - 4, "-mac");
}

static void report_key(struct input_dev *dev, unsigned code, int pressed)
{
    if (swapped_iso_keys()) {
        if (code == KEY_GRAVE)
            code = KEY_102ND;
        else if (code == KEY_102ND)
            code = KEY_GRAVE;
    }
    if (!input_test_bit(dev->key, code))
        return;
    input_key(dev, code, pressed);
    input_sync(dev);
}

/* ---- console ---- */

static void hold(int *held, int bit, int pressed)
{
    *held = pressed ? *held | bit : *held & ~bit;
}

/* Keeps track of the modifiers. 1 if the key is one */
static int modifier(unsigned code, int pressed)
{
    static int caps_down;

    switch (code) {
    case KEY_LEFTSHIFT:
        hold(&shift_held, 1, pressed);
        return 1;
    case KEY_RIGHTSHIFT:
        hold(&shift_held, 2, pressed);
        return 1;
    case KEY_LEFTCTRL:
        hold(&control_held, 1, pressed);
        return 1;
    case KEY_RIGHTCTRL:
        hold(&control_held, 2, pressed);
        return 1;
    case KEY_LEFTALT:
        alt_held = pressed;
        return 1;
    case KEY_RIGHTALT:
        altgr_held = pressed;
        return 1;
    case KEY_CAPSLOCK:
        /* Once, however long it is held */
        if (pressed && !caps_down)
            caps_lock ^= 1;
        caps_down = pressed;
        return 1;
    default:
        return 0;
    }
}

/* The tables of a layout are indexed by scan code, which up to KEY_F12 is the key code */
static uint8_t keyboard_read_character(unsigned scan)
{
    if (scan > KEY_F12)
        return 0;
    if (altgr_held) {
        /* AltGr+Shift has its own level (AltGr+Shift+è is '{' on the Italian
         * layout); keys it leaves out behave as with AltGr alone */
        if (shift_held && current_keymap->altgr_shift_table[scan])
            return current_keymap->altgr_shift_table[scan];
        return current_keymap->altgr_table[scan];
    }
    if (shift_held || caps_lock)
        return current_keymap->shift_table[scan];

    return current_keymap->std_table[scan];
}

/* Byte sent with Ctrl held: letters and @[\\]^_ become C0 codes, '?' is DEL */
static int control_char(uint8_t c)
{
    if (c >= 'a' && c <= 'z')
        return c & 0x1F;
    if ((c >= '@' && c <= '_') || c == ' ')
        return c == ' ' ? 0 : c & 0x1F;
    if (c == '?')
        return 0x7F;

    return -1;
}

void keyboard_key(struct input_dev *dev, unsigned code, int pressed)
{
    const char *seq;
    int c;

    report_key(dev, code, pressed);
    if (modifier(code, pressed))
        return;
    /* A program may have the keyboard for itself (EVIOCGRAB) */
    if (!pressed || dev->grab != NULL || input_keyboard.grab != NULL)
        return;
    seq = key_sequence(code);
    if (seq != NULL) {
        send(seq);
        return;
    }

    c = keyboard_read_character(code);
    if (c == '\b')
        c = 0x7F;               /* Backspace sends DEL, like every terminal */
    if (control_held && c != 0) {
        c = control_char((uint8_t) (c >= 'A' && c <= 'Z' ? c + 32 : c));
        if (c < 0)
            return;
        if (c == 0) {
            console_input(0);
            return;
        }
    }
    if (c == 0)
        return;
    if (alt_held)
        console_input(0x1B);    /* Meta sends ESC first */
    if (c >= 0x80) {
        /* Layout tables are Latin-1: the terminal speaks UTF-8 */
        console_input((char) (0xC0 | (c >> 6)));
        console_input((char) (0x80 | (c & 0x3F)));
        return;
    }
    console_input((char) c);
}

void keyboard_start(void)
{
    input_init();
    keyboard_set_layout(KEYMAP_DEFAULT);
    if (!ps2_present())
        return;
    keyboard_describe(&ps2_keyboard);
    input_register(&ps2_keyboard);
    ps2_init();
}
