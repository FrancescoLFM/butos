#ifndef VGA_H
#define VGA_H

#include <include/def.h>
#include <include/colors.h>

/*
 * VGA text mode 80x25: the frame buffer (two bytes per cell: character and
 * attribute, background in the high nibble) and the CRT controller cursor.
 * The terminal emulator on top of it is drivers/vt.c.
 */

#define VGA_COLS        80
#define VGA_WIDTH       VGA_COLS
#define VGA_ROWS        25

/* Text buffer at physical 0xB8000, through the kernel direct map */
#define VGA_TEXT        ((volatile uint16_t *) 0xC00B8000)

#define VGA_CELL(c, attr)   ((uint16_t) (uint8_t) (c) | ((uint16_t) (attr) << 8))

/* Finds the CRTC ports, sets the cursor shape, turns blinking off (16 background colors) */
void vga_open(void);
void vga_cursor_move(int x, int y);
void vga_cursor_show(int visible);

#endif
