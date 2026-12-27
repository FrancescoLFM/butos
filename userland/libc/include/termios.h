#ifndef _TERMIOS_H
#define _TERMIOS_H

#include <features.h>
#include <sys/types.h>
#include <butos/termios.h>

__BEGIN_DECLS

typedef __b_cc_t     cc_t;
typedef __b_speed_t  speed_t;
typedef __b_tcflag_t tcflag_t;

#define NCCS BUTOS_NCCS

/* extra flags, Linux values (accepted, mostly ignored by the tty driver) */
#define IUCLC   0001000
#define IMAXBEL 0020000
#define IUTF8   0040000
#define OLCUC   0000002
#define ONOCR   0000020
#define ONLRET  0000040
#define OFILL   0000100
#define OFDEL   0000200
#define NLDLY   0000400
#define CRDLY   0003000
#define TABDLY  0014000
#define TAB0    0000000
#define TAB3    0014000
#define XTABS   TAB3
#define BSDLY   0020000
#define VTDLY   0040000
#define FFDLY   0100000
#define CBAUD   0010017
#define CBAUDEX 0010000
#define CRTSCTS 020000000000
#define XCASE   0000004
#define ECHOPRT 0002000
#define ECHOKE  0004000
#define FLUSHO  0010000
#define PENDIN  0040000
#define EXTPROC 0200000
#define VSWTC   7
#define VREPRINT 12
#define VDISCARD 13
#define VEOL2   16

#define B50     0000001
#define B75     0000002
#define B110    0000003
#define B134    0000004
#define B150    0000005
#define B200    0000006
#define B300    0000007
#define B600    0000010
#define B1200   0000011
#define B1800   0000012
#define B2400   0000013
#define B4800   0000014
#define B57600  0010001
#define B230400 0010003

#define TCOOFF  0
#define TCOON   1
#define TCIOFF  2
#define TCION   3

int     tcgetattr(int, struct termios *);
int     tcsetattr(int, int, const struct termios *);
int     tcsendbreak(int, int);
int     tcdrain(int);
int     tcflush(int, int);
int     tcflow(int, int);
pid_t   tcgetsid(int);
pid_t   tcgetpgrp(int);
int     tcsetpgrp(int, pid_t);
void    cfmakeraw(struct termios *);
speed_t cfgetispeed(const struct termios *);
speed_t cfgetospeed(const struct termios *);
int     cfsetispeed(struct termios *, speed_t);
int     cfsetospeed(struct termios *, speed_t);
int     cfsetspeed(struct termios *, speed_t);

__END_DECLS

#endif
