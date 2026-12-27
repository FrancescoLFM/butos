/* Helpers shared by the network tests */
#ifndef TESTS_NET_NET_H
#define TESTS_NET_NET_H

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/wait.h>

/* A failed check ends the test */
#define CHECK(c) \
    do { if (!(c)) { fprintf(stderr, "%s:%d: check failed: %s (errno %d: %s)\n", __FILE__, __LINE__, \
                             #c, errno, strerror(errno)); exit(1); } } while (0)
#define CHECK_EQ(a, b) \
    do { long _a = (long) (a), _b = (long) (b); \
         if (_a != _b) { fprintf(stderr, "%s:%d: %s is %ld, expected %ld (errno %d: %s)\n", __FILE__, \
                                 __LINE__, #a, _a, _b, errno, strerror(errno)); exit(1); } } while (0)
/* The call fails with the given errno */
#define CHECK_ERR(c, e) \
    do { errno = 0; long _r = (long) (c); int _e = errno; \
         if (_r != -1 || _e != (e)) { fprintf(stderr, "%s:%d: %s gave %ld errno %d (%s), expected errno %d\n", \
                                 __FILE__, __LINE__, #c, _r, _e, strerror(_e), (e)); exit(1); } } while (0)

#define SA(p)   ((struct sockaddr *) (p))

__attribute__((unused)) static long now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Child running fn(arg), which exits with its result */
__attribute__((unused)) static pid_t spawn(int (*fn)(void *), void *arg)
{
    pid_t pid = fork();

    CHECK(pid >= 0);
    if (pid == 0)
        _exit(fn(arg));
    return pid;
}

__attribute__((unused)) static void wait_ok(pid_t pid)
{
    int st;

    CHECK_EQ(waitpid(pid, &st, 0), pid);
    CHECK_EQ(st, 0);
}

__attribute__((unused)) static void write_all(int fd, const void *buf, size_t n)
{
    const char *p = buf;

    while (n > 0) {
        ssize_t r = write(fd, p, n);

        CHECK(r > 0);
        p += r;
        n -= (size_t) r;
    }
}

/* Bytes read until n or the end of the file */
__attribute__((unused)) static size_t read_all(int fd, void *buf, size_t n)
{
    size_t done = 0;

    while (done < n) {
        ssize_t r = read(fd, (char *) buf + done, n - done);

        CHECK(r >= 0);
        if (r == 0)
            break;
        done += (size_t) r;
    }
    return done;
}

/* Ready events of one descriptor within ms */
__attribute__((unused)) static int poll1(int fd, int events, int ms)
{
    struct pollfd p = { fd, (short) events, 0 };

    CHECK(poll(&p, 1, ms) >= 0);
    return p.revents;
}

/* Byte i of the pattern used by the bulk transfers */
#define PATTERN(i)  ((unsigned char) ((i) * 7 + ((i) >> 8) * 13 + ((i) >> 16)))

#endif
