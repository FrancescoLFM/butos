#ifndef DRIVERS_VIDEO_FBCON_H
#define DRIVERS_VIDEO_FBCON_H

struct fb;

/*
 * The screen of the terminal emulator (struct vt_display) drawn on a frame
 * buffer, with the 8x16 font in the ROM of the video card: the same CP437
 * glyphs and 16 colors of the VGA text screen.
 */

/* Asks the BIOS for the font. Without one the console never moves to the frame buffer */
void fbcon_load_font(void);
/* The mode of fb changed, or it's the first one: takes the console there (interrupts off) */
void fbcon_mode_changed(struct fb *fb);

#endif
