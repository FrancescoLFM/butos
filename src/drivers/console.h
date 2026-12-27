#ifndef CONSOLE_H
#define CONSOLE_H

#include <include/def.h>

/*
 * System console glue: the tty_console terminal (drivers/tty.c) writes to
 * the terminal emulator (drivers/vt.c) and mirrors to COM1; tty_serial
 * writes to COM1 only. Keyboard bytes go to tty_console; COM1 bytes go to
 * tty_serial while /dev/ttyS0 is open, to tty_console otherwise.
 */

/* Sets up both terminals and clears the screen */
void console_init(void);
/* Kernel output (printk): one character with a VGA attribute, on screen and COM1 */
void console_putc(uint8_t color, char c);
struct vt_display;
/* The screen is now d (width x height pixels): the terminal takes its size (interrupts off) */
void console_set_display(const struct vt_display *d, int width, int height);
/* KDSETMODE: whether a program draws on the screen instead of the console */
void console_set_graphics(int on);
int console_graphics(void);
/* Input byte from the keyboard interrupt */
void console_input(char c);
/* Input byte from the COM1 interrupt */
void console_serial_input(char c);

#endif
