#ifndef DRIVERS_KB_H
#define DRIVERS_KB_H

#include <include/def.h>

/**
 * Documented at: https://wiki.osdev.org/%228042%22_PS/2_Controller
 */

#define KEYBOARD_DATA_PORT          0x60
#define KEYBOARD_STATUS_REGISTER    0x64
#   define OUTPUT_BUFFER_STATUS     BIT(0)
#   define INPUT_BUFFER_STATUS      BIT(1)
#   define SYSTEM_FLAG              BIT(2)
#   define COMMAND_DATA             BIT(3)
#   define TIME_OUT_ERROR           BIT(6)
#   define PARITY_ERROR             BIT(7)
#define KEYBOARD_COMMAND_REGISTER   0x64

#define RELEASED_KEY        BIT(7)

/* standard ctrl scancodes */
#define LEFT_SHIFT_KEY      0x2A
#define RIGHT_SHIFT_KEY     0x36
#define CAPS_LOCK_KEY       0x3A
#define LEFT_CONTROL_KEY    0x1D
#define ALT_KEY             0x38

/* extended ctrl scancodes */

#define RIGHT_CONTROL_KEY   0x1D
#define MOD_KEY             0X5B
#define ALTGR_KEY           0x38

/* Arrows (extended) */
#define UP_ARROW_KEY        0x48
#define RIGHT_ARROW_KEY     0x4D
#define LEFT_ARROW_KEY      0x4B
#define DOWN_ARROW_KEY      0x50
#define HOME_KEY            0x47
#define END_KEY             0x4F
#define PAGE_UP_KEY         0x49
#define PAGE_DOWN_KEY       0x51
#define INSERT_KEY          0x52
#define DELETE_KEY          0x53
#define KEYPAD_ENTER_KEY    0x1C
#define KEYPAD_SLASH_KEY    0x35

/* Starts with the KEYMAP_DEFAULT layout (make KEYMAP=<name>, "it" otherwise), keys go to the
   console terminal: arrows, Home, End, PgUp, PgDn, Ins, Del and F1-F12 as xterm sequences,
   Ctrl+letter as control codes, Alt+key as ESC key, Latin-1 characters as UTF-8 */
void keyboard_start(void);
/* Selects a layout of src/drivers/keymaps.h by name ("it", "us"), 1 if there is none */
int keyboard_set_layout(const char *name);
const char *keyboard_layout(void);
/* Names of the available layouts separated by spaces */
void keyboard_list_layouts(char *buf, size_t size);

#endif