/*
 * A terminal inside texted: a shell on a pseudo terminal and the screen it
 * writes on, kept as a grid of cells. It understands what the console of butos
 * does (src/drivers/vt.c), the alternate screen and the line drawing characters.
 */
#ifndef TEXTED_TERM_H
#define TEXTED_TERM_H

struct term;

/* Starts the shell in directory dir (NULL: this one). NULL if it can't, with errno */
struct term *term_open(int rows, int cols, const char *dir);

/* Hangs up */
void term_close(struct term *t);

/* To poll for input */
int term_fd(const struct term *t);

/* Takes what the programs have written. 0 when there is nobody left */
int term_read(struct term *t);

/* Has the shell ended? It may have left behind programs that keep the terminal open */
int term_ended(struct term *t);

/* Keys typed */
void term_send(struct term *t, const char *s, int n);

void term_resize(struct term *t, int rows, int cols);

/* A row, with its colors, as calls to add; it ends with normal attributes */
void term_draw(const struct term *t, int row, void (*add)(void *to, const char *s, int n), void *to);

/* Where the cursor is, from 0. 0 if it is hidden */
int term_cursor(const struct term *t, int *row, int *col);

/* 0 if all is well; otherwise says what isn't on standard output */
int term_self_test(void);

#endif
