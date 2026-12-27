/* Pipes: concurrent producer/consumer, EOF, EPIPE/SIGPIPE, O_NONBLOCK, FIONREAD, poll */
#include "rt.h"

#define TOTAL (300 * 1024)

static int fds[2];

static int producer(void *arg)
{
    static unsigned char buf[3000];
    unsigned long sent = 0;

    (void) arg;
    sc1(close, fds[0]);
    while (sent < TOTAL) {
        unsigned long n = TOTAL - sent < sizeof(buf) ? TOTAL - sent : sizeof(buf);

        for (unsigned long i = 0; i < n; i++)
            buf[i] = (unsigned char) ((sent + i) * 7 + 3);
        if (write_full(fds[1], buf, n) != (long) n)
            return 1;
        sent += n;
    }
    return 0;
}

static int writer_to_closed(void *arg)
{
    (void) arg;
    sc1(close, fds[0]);
    sc3(write, fds[1], "x", 1);
    return 0;
}

int main(int argc, char **argv, char **envp)
{
    static unsigned char buf[4096];
    unsigned long got = 0;
    pid_t pid;
    int status;
    long r;

    (void) argc;
    (void) argv;
    (void) envp;

    CHECK_EQ(sc1(pipe, fds), 0);
    pid = spawn(producer, NULL);
    sc1(close, fds[1]);
    while ((r = sc3(read, fds[0], buf, 1000 + got % 2000)) > 0) {
        for (long i = 0; i < r; i++)
            if (buf[i] != (unsigned char) ((got + (unsigned long) i) * 7 + 3))
                fail("byte %lu corrupted", got + (unsigned long) i);
        got += (unsigned long) r;
    }
    CHECK_EQ(r, 0);
    CHECK_EQ(got, TOTAL);
    CHECK_EQ(wait_for(pid), 0);
    sc1(close, fds[0]);

    /* Writing with no reader: SIGPIPE kills by default... */
    CHECK_EQ(sc1(pipe, fds), 0);
    pid = spawn(writer_to_closed, NULL);
    sc1(close, fds[0]);
    sc1(close, fds[1]);
    status = wait_for(pid);
    CHECK(WIFSIGNALED(status));
    CHECK_EQ(WTERMSIG(status), SIGPIPE);

    /* ...or EPIPE when ignored */
    {
        struct butos_sigaction sa;

        memset(&sa, 0, sizeof(sa));
        sa.sa_handler = BUTOS_SIG_IGN;
        sc3(sigaction, SIGPIPE, &sa, 0);
        CHECK_EQ(sc1(pipe, fds), 0);
        sc1(close, fds[0]);
        CHECK_EQ(sc3(write, fds[1], "x", 1), -EPIPE);
        sc1(close, fds[1]);
    }

    /* Non-blocking ends, FIONREAD, poll, lseek */
    {
        struct pollfd p[2];
        int avail = -1;

        CHECK_EQ(sc1(pipe, fds), 0);
        CHECK_EQ(sc3(fcntl, fds[0], F_SETFL, O_NONBLOCK), 0);
        CHECK(sc3(fcntl, fds[0], F_GETFL, 0) & O_NONBLOCK);
        CHECK_EQ(sc3(read, fds[0], buf, 10), -EAGAIN);
        p[0].fd = fds[0];
        p[0].events = POLLIN;
        p[1].fd = fds[1];
        p[1].events = POLLOUT;
        CHECK_EQ(sc3(poll, p, 2, 0), 1);
        CHECK(p[1].revents & POLLOUT);
        CHECK_EQ(sc3(write, fds[1], "hello", 5), 5);
        CHECK_EQ(sc3(poll, p, 1, 100), 1);
        CHECK(p[0].revents & POLLIN);
        CHECK_EQ(sc3(ioctl, fds[0], FIONREAD, &avail), 0);
        CHECK_EQ(avail, 5);
        CHECK_EQ(sc3(lseek, fds[0], 0, SEEK_SET), -ESPIPE);
        CHECK_EQ(sc3(read, fds[0], buf, 10), 5);
        CHECK(!memcmp(buf, "hello", 5));
        CHECK_EQ(sc3(write, fds[0], "x", 1), -EBADF);
        CHECK_EQ(sc3(read, fds[1], buf, 1), -EBADF);
        sc1(close, fds[1]);
        CHECK_EQ(sc3(read, fds[0], buf, 10), 0);
        sc1(close, fds[0]);
    }

    /* Fill the pipe completely in non-blocking mode */
    {
        long total = 0;

        CHECK_EQ(sc1(pipe, fds), 0);
        CHECK_EQ(sc3(fcntl, fds[1], F_SETFL, O_NONBLOCK), 0);
        memset(buf, 'a', sizeof(buf));
        while ((r = sc3(write, fds[1], buf, sizeof(buf))) > 0)
            total += r;
        CHECK_EQ(r, -EAGAIN);
        CHECK(total >= 4096);
        sc1(close, fds[0]);
        sc1(close, fds[1]);
    }
    return 0;
}
