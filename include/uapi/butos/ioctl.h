#ifndef _BUTOS_IOCTL_H
#define _BUTOS_IOCTL_H

/* tty requests, same numbers as Linux */
#define TCGETS          0x5401  /* struct termios * */
#define TCSETS          0x5402
#define TCSETSW         0x5403
#define TCSETSF         0x5404
#define TCFLSH          0x540B  /* int queue */
#define TIOCSCTTY       0x540E
#define TIOCGPGRP       0x540F  /* pid_t * */
#define TIOCSPGRP       0x5410  /* const pid_t * */
#define TIOCGWINSZ      0x5413  /* struct winsize * */
#define TIOCSWINSZ      0x5414
#define FIONREAD        0x541B  /* int *: bytes ready to read */
#define TIOCNOTTY       0x5422

/* Butos console requests */
#define KDSETKEYMAP     0x4B80  /* const char *name ("it", "us") */
#define KDGETKEYMAP     0x4B81  /* char name[16] */
#define KDLISTKEYMAP    0x4B82  /* char buf[256]: names separated by spaces */

#endif
