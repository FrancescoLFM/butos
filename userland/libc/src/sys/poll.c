/* poll and select (implemented on top of poll) */

#include <poll.h>
#include <signal.h>
#include <sys/select.h>
#include "../internal/syscall.h"

int poll(struct pollfd *fds, nfds_t n, int timeout)
{
    return __sc3(SYS_poll, fds, n, timeout);
}

int select(int n, fd_set *rfds, fd_set *wfds, fd_set *efds, struct timeval *tv)
{
    struct pollfd pfd[64];
    int cnt = 0, fd, i, r, ready = 0;
    int timeout = -1;

    if (n < 0 || n > FD_SETSIZE) {
        errno = EINVAL;
        return -1;
    }
    for (fd = 0; fd < n; fd++) {
        short ev = 0;
        if (rfds && FD_ISSET(fd, rfds))
            ev |= POLLIN;
        if (wfds && FD_ISSET(fd, wfds))
            ev |= POLLOUT;
        if (efds && FD_ISSET(fd, efds))
            ev |= POLLPRI;
        if (!ev)
            continue;
        if (cnt == 64) {
            errno = EINVAL;
            return -1;
        }
        pfd[cnt].fd = fd;
        pfd[cnt].events = ev;
        pfd[cnt].revents = 0;
        cnt++;
    }
    if (tv)
        timeout = (int) (tv->tv_sec * 1000 + (tv->tv_usec + 999) / 1000);
    r = poll(pfd, (nfds_t) cnt, timeout);
    if (r < 0)
        return -1;
    if (rfds)
        FD_ZERO(rfds);
    if (wfds)
        FD_ZERO(wfds);
    if (efds)
        FD_ZERO(efds);
    for (i = 0; i < cnt; i++) {
        short re = pfd[i].revents;
        int hit = 0;
        if (re & POLLNVAL) {
            errno = EBADF;
            return -1;
        }
        if (rfds && (pfd[i].events & POLLIN) && (re & (POLLIN | POLLHUP | POLLERR))) {
            FD_SET(pfd[i].fd, rfds);
            hit++;
        }
        if (wfds && (pfd[i].events & POLLOUT) && (re & (POLLOUT | POLLERR))) {
            FD_SET(pfd[i].fd, wfds);
            hit++;
        }
        if (efds && (pfd[i].events & POLLPRI) && (re & POLLPRI)) {
            FD_SET(pfd[i].fd, efds);
            hit++;
        }
        ready += hit;
    }
    if (tv && r == 0) {
        tv->tv_sec = 0;
        tv->tv_usec = 0;
    }
    return ready;
}

int pselect(int n, fd_set *rfds, fd_set *wfds, fd_set *efds, const struct timespec *ts,
            const sigset_t *mask)
{
    struct timeval tv, *tvp = NULL;
    sigset_t old;
    int r, e;

    if (ts) {
        tv.tv_sec = ts->tv_sec;
        tv.tv_usec = (ts->tv_nsec + 999) / 1000;
        tvp = &tv;
    }
    if (mask)
        sigprocmask(SIG_SETMASK, mask, &old);
    r = select(n, rfds, wfds, efds, tvp);
    e = errno;
    if (mask)
        sigprocmask(SIG_SETMASK, &old, NULL);
    errno = e;
    return r;
}
