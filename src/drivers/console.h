#ifndef CONSOLE_H
#define CONSOLE_H

#include <include/def.h>
#include <fs/file.h>

/*
 * System console: output on VGA text mode mirrored to COM1, input from the
 * PS/2 keyboard and COM1 through a minimal line discipline (canonical mode
 * with echo and erase, Ctrl+D end of file, Ctrl+C/Ctrl+\/Ctrl+Z signals to
 * the foreground process group, raw mode when ICANON is cleared). Readers
 * sleep until input arrives. /dev/console and /dev/tty open it.
 */

#define CONSOLE_INPUT_MAX   1024

void console_init(void);
/* Kernel output (printk): one character on VGA and serial */
void console_putc(uint8_t color, char c);
/* Input byte from a driver interrupt (keyboard, serial) */
void console_input(char c);
/* Opens the console as a struct file */
int console_open(int flags, const char *path, struct file **out);

#endif
