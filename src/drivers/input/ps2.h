#ifndef DRIVERS_PS2_H
#define DRIVERS_PS2_H

#include <include/def.h>

/*
 * 8042 controller: the keyboard and, behind the second port, the mouse share
 * its data register.
 * https://wiki.osdev.org/%228042%22_PS/2_Controller
 */

/* Whether there is a controller: recent machines may only have USB */
int ps2_present(void);
/* Finds the mouse and takes IRQ 1 and 12. Interrupts disabled */
void ps2_init(void);

/* Sends a byte to the keyboard and waits for the answer (ACK), 0 or -EIO */
int ps2_keyboard_write(uint8_t byte);

/* Defined by keyboard.c: a byte sent by the keyboard */
void keyboard_scancode(uint8_t scan);
/* Defined by mouse.c. mouse_probe returns 0 if there is one, already reporting */
int mouse_probe(void);
void mouse_byte(uint8_t byte);

/* For mouse_probe: a byte to the mouse, and one from it (-EIO after some time) */
int ps2_mouse_write(uint8_t byte);
int ps2_mouse_read(void);

#endif
