#include <arch/idt.h>
#include <libs/string.h>
#include <drivers/keyboard.h>
#include <drivers/console.h>
#include <include/asm.h>
#include <include/trigger.h>
#include <drivers/keymaps.h>

#define EXTENDED_SCANCODE         0xE0
#define RELEASED(SCAN)            ((SCAN) | RELEASED_KEY)
#define UNRELEASED(SCAN)          ((SCAN) & ~RELEASED_KEY)


#ifndef KEYMAP_DEFAULT
#define KEYMAP_DEFAULT  "it"
#endif

static const struct keymap *current_keymap = &keymaps[0];

/* Modifier state: the table a key reads from depends on what is held right now */
static int shift_held = 0;      /* bit 0 left shift, bit 1 right shift */
static int altgr_held = 0;
static int caps_lock = 0;
trigger_t extended = 0;
/* Either control key is held: letters become control characters (Ctrl+D is 0x04) */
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

/* Function keys of the keyboard (not extended): F1-F12 as xterm sequences */
static const char *function_key(uint8_t scan)
{
    switch (scan) {
    case 0x3B: return "\033OP";
    case 0x3C: return "\033OQ";
    case 0x3D: return "\033OR";
    case 0x3E: return "\033OS";
    case 0x3F: return "\033[15~";
    case 0x40: return "\033[17~";
    case 0x41: return "\033[18~";
    case 0x42: return "\033[19~";
    case 0x43: return "\033[20~";
    case 0x44: return "\033[21~";
    case 0x57: return "\033[23~";
    case 0x58: return "\033[24~";
    default:   return NULL;
    }
}

/* Extended navigation keys as VT100 / xterm sequences */
static const char *extended_key(uint8_t scan)
{
    switch (scan) {
    case UP_ARROW_KEY:      return "\033[A";
    case DOWN_ARROW_KEY:    return "\033[B";
    case RIGHT_ARROW_KEY:   return "\033[C";
    case LEFT_ARROW_KEY:    return "\033[D";
    case HOME_KEY:          return "\033[H";
    case END_KEY:           return "\033[F";
    case INSERT_KEY:        return "\033[2~";
    case DELETE_KEY:        return "\033[3~";
    case PAGE_UP_KEY:       return "\033[5~";
    case PAGE_DOWN_KEY:     return "\033[6~";
    case KEYPAD_ENTER_KEY:  return "\r";
    case KEYPAD_SLASH_KEY:  return "/";
    default:                return NULL;
    }
}

static
uint16_t keyboard_get_scancode()
{
    uint8_t scan = 0;

    scan = inb(KEYBOARD_DATA_PORT);
    io_delay();
    
    return scan;
}

/* Tracks the modifiers, press and release */
static
void keyboard_modifier(uint8_t scan, int ext)
{
    int pressed = !(scan & RELEASED_KEY);
    int bit;

    scan = UNRELEASED(scan);
    if (!ext) switch (scan) {
        case LEFT_SHIFT_KEY:
        case RIGHT_SHIFT_KEY:
            bit = scan == LEFT_SHIFT_KEY ? 1 : 2;
            shift_held = pressed ? (shift_held | bit) : (shift_held & ~bit);
            break;

        case CAPS_LOCK_KEY:
            if (pressed)
                caps_lock ^= 1;
            break;

        case LEFT_CONTROL_KEY:
            control_held = pressed;
            break;
    } else switch (scan) {
        case ALTGR_KEY:
            altgr_held = pressed;
            break;

        case RIGHT_CONTROL_KEY:
            control_held = pressed;
            break;
    }
}

static
uint8_t keyboard_read_character(uint8_t scan)
{
    if (scan & RELEASED_KEY)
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

static void keyboard_handler(struct trapframe *regs)
{
    uint8_t scan, key;
    const char *seq;
    int ext, c;

    (void) regs;    /* needed for irq */

    ext = trigger_is_set(&extended);
    scan = keyboard_get_scancode();
    if (scan == EXTENDED_SCANCODE) {
        trigger_set(&extended);
        return;
    }
    key = UNRELEASED(scan);
    if ((!ext && (key == LEFT_SHIFT_KEY || key == RIGHT_SHIFT_KEY || key == CAPS_LOCK_KEY ||
                  key == LEFT_CONTROL_KEY || key == ALT_KEY)) ||
        (ext && (key == RIGHT_CONTROL_KEY || key == ALTGR_KEY))) {
        if (!ext && key == ALT_KEY)
            alt_held = !(scan & RELEASED_KEY);
        keyboard_modifier(scan, ext);
        return;
    }
    if (scan & RELEASED_KEY)
        return;
    if (ext) {
        seq = extended_key(key);
        if (seq != NULL)
            send(seq);
        return;
    }
    seq = function_key(key);
    if (seq != NULL) {
        send(seq);
        return;
    }

    c = keyboard_read_character(scan);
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

/**
 * Sets the irq for the keyboard to work
 */
void keyboard_start(void)
{
    keyboard_set_layout(KEYMAP_DEFAULT);
    /* Drop whatever the controller buffered during boot */
    while (inb(KEYBOARD_STATUS_REGISTER) & OUTPUT_BUFFER_STATUS)
        inb(KEYBOARD_DATA_PORT);
    irq_set_handler(1, keyboard_handler);
}

/* implement a function to deactivate the keyboard */
