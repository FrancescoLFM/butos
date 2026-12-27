/* Pseudo terminals: /dev/ptmx and /dev/pts/<n> */

#include <pty.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>

int posix_openpt(int flags)
{
    return open("/dev/ptmx", flags);
}

/* The slave belongs to whoever opened the master: nothing to grant */
int grantpt(int fd)
{
    int n;

    if (ioctl(fd, TIOCGPTN, &n) == 0)
        return 0;
    if (errno != EBADF)
        errno = EINVAL;
    return -1;
}

int unlockpt(int fd)
{
    int off = 0;

    if (ioctl(fd, TIOCSPTLCK, &off) == 0)
        return 0;
    if (errno != EBADF)
        errno = EINVAL;
    return -1;
}

int ptsname_r(int fd, char *buf, size_t size)
{
    int n;

    if (ioctl(fd, TIOCGPTN, &n) < 0)
        return errno;
    return snprintf(buf, size, "/dev/pts/%d", n) >= (int) size ? ERANGE : 0;
}

char *ptsname(int fd)
{
    static char buf[24];
    int e = ptsname_r(fd, buf, sizeof buf);

    if (e) {
        errno = e;
        return NULL;
    }
    return buf;
}

int openpty(int *master, int *slave, char *name, const struct termios *tio, const struct winsize *ws)
{
    char path[24];
    int m = posix_openpt(O_RDWR | O_NOCTTY), s, e;

    if (m < 0)
        return -1;
    e = unlockpt(m) < 0 ? errno : ptsname_r(m, path, sizeof path);
    s = e ? -1 : open(path, O_RDWR | O_NOCTTY);
    if (s < 0) {
        if (!e)
            e = errno;
        close(m);
        errno = e;
        return -1;
    }
    if (tio)
        tcsetattr(s, TCSANOW, tio);
    if (ws)
        ioctl(s, TIOCSWINSZ, ws);
    if (name)
        strcpy(name, path);
    *master = m;
    *slave = s;
    return 0;
}

int login_tty(int fd)
{
    setsid();
    if (ioctl(fd, TIOCSCTTY, 0) < 0)
        return -1;
    for (int i = 0; i < 3; i++)
        dup2(fd, i);
    if (fd > 2)
        close(fd);
    return 0;
}

pid_t forkpty(int *master, char *name, const struct termios *tio, const struct winsize *ws)
{
    int m, s, e;
    pid_t pid;

    if (openpty(&m, &s, name, tio, ws) < 0)
        return -1;
    pid = fork();
    if (pid == 0) {
        close(m);
        if (login_tty(s) < 0)
            _exit(1);
        return 0;
    }
    e = errno;
    close(s);
    if (pid < 0) {
        close(m);
        errno = e;
        return -1;
    }
    *master = m;
    return pid;
}
