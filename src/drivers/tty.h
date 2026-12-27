#ifndef DRIVERS_TTY_H
#define DRIVERS_TTY_H

#include <include/def.h>
#include <fs/file.h>
#include <proc/proc.h>
#include <butos/termios.h>

/*
 * Terminals and their termios line discipline.
 *
 * Input (from interrupt handlers) goes through tty_input: input flags
 * (ISTRIP, INLCR, IGNCR, ICRNL, IXON), signal characters (ISIG: VINTR,
 * VQUIT, VSUSP to the foreground process group), canonical editing
 * (ICANON: VERASE, VWERASE, VKILL, VEOF, VEOL, VLNEXT) with echo (ECHO,
 * ECHOE, ECHOK, ECHONL, ECHOCTL); read() then follows ICANON or
 * VMIN/VTIME. Output goes through OPOST/ONLCR/OCRNL.
 *
 * Job control: a session leader without a controlling terminal acquires
 * the tty it opens (unless O_NOCTTY; never init, pid 1) or one it calls
 * TIOCSCTTY on. Reading from the controlling terminal in a background
 * process group raises SIGTTIN (-EIO if it is ignored or blocked), writing
 * with TOSTOP set and changing the settings raise SIGTTOU. When the session
 * leader exits the foreground group gets SIGHUP and the terminal is free
 * again.
 *
 * Instances: tty_console (/dev/console: VGA through the VT100 emulator and
 * COM1, input from the PS/2 keyboard and from COM1 while /dev/ttyS0 is
 * closed), tty_serial (/dev/ttyS0: COM1 only) and the slaves of the pseudo
 * terminals (/dev/pts/<n>, drivers/pty.c).
 */

#define TTY_BUF     4096

struct tty {
    const char *name;
    /* Writes processed output to the device (interrupts off) */
    void (*output)(struct tty *t, const char *buf, size_t n);
    /* How many bytes output takes now; NULL: any number, at once */
    size_t (*room)(struct tty *t);
    /* The last descriptor was closed (may free the tty); NULL: nothing to do */
    void (*closed)(struct tty *t);
    uint32_t rdev;              /* device number */
    int hung;                   /* hung up for good: EOF for readers, -EIO for the rest */
    off_t generation;           /* files opened before the last TIOCVHANGUP are hung up too */
    struct termios tios;
    struct winsize ws;
    pid_t pgrp;                 /* foreground process group, 0 if none */
    pid_t sid;                  /* session it controls, 0 if none */
    /* Input ready for read(): canonical mode only has whole lines here */
    uint16_t rbuf[TTY_BUF];
    size_t rhead, rcount;
    /* Line being edited (canonical mode) */
    char line[TTY_BUF];
    size_t line_len;
    int lnext;                  /* the next character is taken literally */
    int column;                 /* output column, for erasing tabs */
    int line_column;            /* column where the line being edited starts */
    int opens;
    struct wait_queue read_wait;
    struct wait_queue room_wait;    /* writers waiting for room in the output or in the input */
};

extern struct tty tty_console;
extern struct tty tty_serial;

/* Default settings (cooked mode, echo, signals) and window size */
void tty_init(struct tty *t, const char *name, void (*output)(struct tty *, const char *, size_t),
              int rows, int cols);
/* One received byte (called with interrupts disabled) */
void tty_input(struct tty *t, char c);
/* Kernel output through the tty's output processing (interrupts off) */
void tty_kwrite(struct tty *t, const char *buf, size_t n);
/* devfs open hook: sets the file ops, may make it the controlling terminal */
int tty_open(struct tty *t, struct file *f);
/* /dev/tty: the controlling terminal of the caller, -ENXIO if none */
int tty_open_ctty(struct file *f);
/* The session leader sid exited: hang up its terminal */
void tty_session_exit(struct tty *t, pid_t sid);

/* For drivers whose input and output can fill up (pseudo terminals) */
/* Bytes tty_input can take without losing any */
size_t tty_input_room(struct tty *t);
void tty_wake_room(struct tty *t);
/* The device is gone: SIGHUP to its session, no more input or output */
void tty_hangup(struct tty *t);
/* TIOCSWINSZ: SIGWINCH to the foreground group if the size is another one */
void tty_set_size(struct tty *t, const struct winsize *ws);
/* ioctl; master: on behalf of the other side, which job control doesn't concern */
int tty_control(struct tty *t, unsigned long request, unsigned long arg, int master);

#endif
