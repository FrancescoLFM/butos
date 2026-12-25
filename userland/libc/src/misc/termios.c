/* termios on top of the tty ioctls */

#include <termios.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>

int tcgetattr(int fd, struct termios *t)
{
    return ioctl(fd, TCGETS, t);
}

int tcsetattr(int fd, int act, const struct termios *t)
{
    int req;

    switch (act) {
    case TCSANOW: req = TCSETS; break;
    case TCSADRAIN: req = TCSETSW; break;
    case TCSAFLUSH: req = TCSETSF; break;
    default:
        errno = EINVAL;
        return -1;
    }
    return ioctl(fd, req, t);
}

int tcflush(int fd, int queue)
{
    return ioctl(fd, TCFLSH, queue);
}

int tcdrain(int fd)
{
    struct termios t;
    /* output is written synchronously: just validate the descriptor */
    return tcgetattr(fd, &t);
}

int tcsendbreak(int fd, int dur)
{
    (void) dur;
    return tcdrain(fd);
}

int tcflow(int fd, int act)
{
    (void) act;
    return tcdrain(fd);
}

pid_t tcgetpgrp(int fd)
{
    pid_t pg;
    if (ioctl(fd, TIOCGPGRP, &pg) < 0)
        return -1;
    return pg;
}

int tcsetpgrp(int fd, pid_t pg)
{
    return ioctl(fd, TIOCSPGRP, &pg);
}

void cfmakeraw(struct termios *t)
{
    t->c_iflag &= ~(tcflag_t) (IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    t->c_oflag &= ~(tcflag_t) OPOST;
    t->c_lflag &= ~(tcflag_t) (ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    t->c_cflag &= ~(tcflag_t) (CSIZE | PARENB);
    t->c_cflag |= CS8;
    t->c_cc[VMIN] = 1;
    t->c_cc[VTIME] = 0;
}

speed_t cfgetospeed(const struct termios *t)
{
    return t->c_cflag & CBAUD;
}

speed_t cfgetispeed(const struct termios *t)
{
    return cfgetospeed(t);
}

int cfsetospeed(struct termios *t, speed_t s)
{
    if (s & ~(speed_t) CBAUD) {
        errno = EINVAL;
        return -1;
    }
    t->c_cflag = (t->c_cflag & ~(tcflag_t) CBAUD) | s;
    t->c_ospeed = s;
    return 0;
}

int cfsetispeed(struct termios *t, speed_t s)
{
    if (s == 0)
        return 0;
    if (s & ~(speed_t) CBAUD) {
        errno = EINVAL;
        return -1;
    }
    t->c_ispeed = s;
    return cfsetospeed(t, s);
}

int cfsetspeed(struct termios *t, speed_t s)
{
    return cfsetospeed(t, s);
}
