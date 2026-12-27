#ifndef DRIVERS_KB_H
#define DRIVERS_KB_H

#include <include/def.h>

struct input_dev;

/*
 * What every keyboard has in common, whatever it is connected to: keys are
 * reported by its /dev/input device and go to the console terminal, translated
 * by the layout KEYMAP_DEFAULT (make KEYMAP=<name>, "it" otherwise): arrows,
 * Home, End, PgUp, PgDn, Ins, Del and F1-F12 as xterm sequences, Ctrl+letter as
 * control codes, Alt+key as ESC key, Latin-1 characters as UTF-8. The console
 * gets nothing while a program holds EVIOCGRAB.
 */

/* Fills what dev can report: the keys up to KEY_COMPOSE and the leds */
void keyboard_describe(struct input_dev *dev);
/* Key code (KEY_*) pressed (again, if it was already) or released on dev. Interrupts disabled */
void keyboard_key(struct input_dev *dev, unsigned code, int pressed);

/* Starts the PS/2 keyboard and mouse, if there is their controller (input/ps2.c) */
void keyboard_start(void);
/* Selects a layout of src/drivers/keymaps.h by name ("it", "us"), 1 if there is none */
int keyboard_set_layout(const char *name);
const char *keyboard_layout(void);
/* Names of the available layouts separated by spaces */
void keyboard_list_layouts(char *buf, size_t size);

#endif
