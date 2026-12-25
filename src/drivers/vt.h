#ifndef DRIVERS_VT_H
#define DRIVERS_VT_H

#include <include/def.h>

/*
 * VT100/ANSI terminal emulator on the VGA text screen (80x25), roughly the
 * subset of the Linux console / xterm that full-screen programs use:
 *   C0: BEL (ignored), BS, HT (8 columns), LF/VT/FF, CR, ESC
 *   ESC 7 / ESC 8 (save/restore cursor and attributes), ESC D, ESC E, ESC M,
 *   ESC c (reset)
 *   CSI A B C D E F G H f d e a ` (cursor), J K X (erase), L M @ P (insert /
 *   delete lines and characters), S T (scroll), r (scroll region),
 *   s u (save/restore), m (SGR: 0 1 2 4 5 7 22 24 25 27 30-37 38 39 40-47 48
 *   49 90-97 100-107; 256/true colors map to the nearest of the 16),
 *   ?25 h/l (cursor), ?7 h/l (autowrap), 5n/6n (status / cursor position
 *   reports), c (device attributes)
 * Lines wrap the xterm way (the cursor stays on the last column until the
 * next printable character).
 */

/* Clears the screen */
void vt_init(void);
/* Interprets bytes written to the console (interrupts must be off) */
void vt_write(const char *buf, size_t n);
/* Kernel messages: one character with a VGA attribute, '\n' also returns the carriage */
void vt_kputc(uint8_t attr, char c);
/* Where answers to reports go (the console input) */
void vt_set_reply(void (*reply)(const char *s));

#endif
