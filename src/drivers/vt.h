#ifndef DRIVERS_VT_H
#define DRIVERS_VT_H

#include <include/def.h>

/*
 * VT100/ANSI terminal emulator, roughly the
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
 *
 * The emulator works on a grid of cells in memory and then has a struct
 * vt_display draw those that changed: the VGA text screen (drivers/vga.c) or
 * a frame buffer (drivers/video/fbcon.c). A cell is what the VGA text mode
 * has: a CP437 character and an attribute (VGA_CELL).
 */

struct vt_display {
    int cols, rows;
    /* n cells of row y, from column x on */
    void (*draw)(int x, int y, int n, const uint16_t *cells);
    /* The cursor moved, appeared or went away; cell is the one it is on */
    void (*cursor)(int x, int y, int visible, uint16_t cell);
    /* Before everything is drawn again */
    void (*clear)(void);
    /* Moves what is drawn on rows [first, last] up by n rows (down if negative), the others keep
       what they had. NULL or -1: not done, the rows are drawn again */
    int (*scroll)(int first, int last, int n);
    int soft_cursor;        /* drawn over the cell, not by the hardware */
};

/* Clears the screen */
void vt_init(const struct vt_display *d);
/* Moves to another display, or to its new size, with the text on the screen (interrupts off) */
void vt_set_display(const struct vt_display *d);
/* on: draw nothing, a program has the screen; the text is only kept. off: draw it again */
void vt_suspend(int on);
int vt_suspended(void);
/* Size in use: at most what the emulator can hold */
void vt_get_size(int *cols, int *rows);
/* Interprets bytes written to the console (interrupts must be off) */
void vt_write(const char *buf, size_t n);
/* Kernel messages: one character with a VGA attribute, '\n' also returns the carriage */
void vt_kputc(uint8_t attr, char c);
/* Where answers to reports go (the console input) */
void vt_set_reply(void (*reply)(const char *s));

#endif
