#ifndef _BUTOS_TERMIOS_H
#define _BUTOS_TERMIOS_H

/* Layout and flag values as on Linux i386 */

typedef unsigned char   __b_cc_t;
typedef unsigned int    __b_speed_t;
typedef unsigned int    __b_tcflag_t;

#define BUTOS_NCCS  32

struct termios {
    __b_tcflag_t c_iflag;
    __b_tcflag_t c_oflag;
    __b_tcflag_t c_cflag;
    __b_tcflag_t c_lflag;
    __b_cc_t     c_line;
    __b_cc_t     c_cc[BUTOS_NCCS];
    __b_speed_t  c_ispeed;
    __b_speed_t  c_ospeed;
};

/* c_cc indexes */
#define VINTR       0
#define VQUIT       1
#define VERASE      2
#define VKILL       3
#define VEOF        4
#define VTIME       5
#define VMIN        6
#define VSTART      8
#define VSTOP       9
#define VSUSP       10
#define VEOL        11
#define VWERASE     14
#define VLNEXT      15

/* c_iflag */
#define IGNBRK      0000001
#define BRKINT      0000002
#define IGNPAR      0000004
#define PARMRK      0000010
#define INPCK       0000020
#define ISTRIP      0000040
#define INLCR       0000100
#define IGNCR       0000200
#define ICRNL       0000400
#define IXON        0002000
#define IXANY       0004000
#define IXOFF       0010000

/* c_oflag */
#define OPOST       0000001
#define ONLCR       0000004
#define OCRNL       0000010

/* c_cflag */
#define CSIZE       0000060
#define CS5         0000000
#define CS6         0000020
#define CS7         0000040
#define CS8         0000060
#define CSTOPB      0000100
#define CREAD       0000200
#define PARENB      0000400
#define PARODD      0001000
#define HUPCL       0002000
#define CLOCAL      0004000
#define B0          0000000
#define B9600       0000015
#define B19200      0000016
#define B38400      0000017
#define B115200     0010002

/* c_lflag */
#define ISIG        0000001
#define ICANON      0000002
#define ECHO        0000010
#define ECHOE       0000020
#define ECHOK       0000040
#define ECHONL      0000100
#define NOFLSH      0000200
#define TOSTOP      0000400
#define ECHOCTL     0001000
#define IEXTEN      0100000

/* tcsetattr actions */
#define TCSANOW     0
#define TCSADRAIN   1
#define TCSAFLUSH   2

/* tcflush queues */
#define TCIFLUSH    0
#define TCOFLUSH    1
#define TCIOFLUSH   2

struct winsize {
    unsigned short ws_row;
    unsigned short ws_col;
    unsigned short ws_xpixel;
    unsigned short ws_ypixel;
};

#endif
