#ifndef _BUTOS_IOCTL_H
#define _BUTOS_IOCTL_H

/* tty requests, same numbers as Linux */
#define TCGETS          0x5401  /* struct termios * */
#define TCSETS          0x5402
#define TCSETSW         0x5403
#define TCSETSF         0x5404
#define TCSBRK          0x5409  /* int: send a break (no-op) */
#define TCXONC          0x540A  /* int: flow control (no-op) */
#define TCFLSH          0x540B  /* int queue */
#define TIOCSCTTY       0x540E
#define TIOCGPGRP       0x540F  /* pid_t * */
#define TIOCSPGRP       0x5410  /* const pid_t * */
#define TIOCOUTQ        0x5411  /* int *: bytes not sent yet (0 on a tty) */
#define TIOCGWINSZ      0x5413  /* struct winsize * */
#define TIOCSWINSZ      0x5414
#define FIONREAD        0x541B  /* int *: bytes ready to read */
#define TIOCNOTTY       0x5422
#define FIONBIO         0x5421  /* const int *: nonzero sets O_NONBLOCK */
#define TIOCGSID        0x5429  /* pid_t *: session of the terminal */
#define TIOCGPTN        0x80045430u /* unsigned *: number of the pty of this master (/dev/pts/<n>) */
#define TIOCSPTLCK      0x40045431  /* const int *: nonzero locks the slave, new ones are locked */
#define TIOCGPTLCK      0x80045439u /* int * */
#define FIONCLEX        0x5450
#define FIOCLEX         0x5451

/* Butos console requests */
/* Like vhangup(2): whoever has the terminal open loses it, but not whoever opens it
   from now on, so a new login has it for itself. For the superuser */
#define TIOCVHANGUP     0x5437
#define KDSETKEYMAP     0x4B80  /* const char *name ("it", "us") */
#define KDGETKEYMAP     0x4B81  /* char name[16] */
#define KDLISTKEYMAP    0x4B82  /* char buf[256]: names separated by spaces */
/* KD_GRAPHICS: the console stops drawing on the frame buffer, a program does. Back to
   KD_TEXT also when the last descriptor of /dev/fb0 is closed */
#define KDSETMODE       0x4B3A  /* int KD_* */
#define KDGETMODE       0x4B3B  /* int * */
#define KD_TEXT         0
#define KD_GRAPHICS     1

#endif
