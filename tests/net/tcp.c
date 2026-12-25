/* TCP over the loopback interface: connections, closing, errors, options, flow control */

#include "tcp.h"
#include <sys/time.h>

static void nonblock(int fd, int on)
{
    CHECK_EQ(fcntl(fd, F_SETFL, on ? O_NONBLOCK : 0), 0);
}

static int so_error(int fd)
{
    int err = -1;
    socklen_t len = sizeof(err);

    CHECK_EQ(getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len), 0);
    return err;
}

static void test_basic(void)
{
    struct sockaddr_in a, me, peer;
    socklen_t len = sizeof(peer);
    int l = listener(&a, 5), c, s, n;
    char buf[64];

    CHECK_EQ(poll1(l, POLLIN, 0), 0);
    c = client(&a);
    CHECK_EQ(poll1(l, POLLIN, 1000), POLLIN);
    s = accept(l, SA(&peer), &len);
    CHECK(s >= 0);
    len = sizeof(me);
    CHECK_EQ(getsockname(c, SA(&me), &len), 0);
    CHECK_EQ(me.sin_port, peer.sin_port);
    CHECK_EQ(ntohl(peer.sin_addr.s_addr), INADDR_LOOPBACK);
    CHECK_EQ(getpeername(c, SA(&peer), &len), 0);
    CHECK_EQ(peer.sin_port, a.sin_port);
    CHECK_ERR(connect(c, SA(&a), sizeof(a)), EISCONN);
    CHECK_ERR(accept(c, NULL, NULL), EINVAL);

    CHECK_EQ(poll1(c, POLLIN | POLLOUT, 0), POLLOUT);
    CHECK_EQ(write(c, "hello", 5), 5);
    CHECK_EQ(poll1(s, POLLIN, 1000), POLLIN);
    CHECK_EQ(ioctl(s, FIONREAD, &n), 0);
    CHECK_EQ(n, 5);
    CHECK_EQ(recv(s, buf, sizeof(buf), MSG_PEEK), 5);
    CHECK_EQ(read(s, buf, 2), 2);
    CHECK_EQ(read(s, buf + 2, 60), 3);
    CHECK(!memcmp(buf, "hello", 5));
    CHECK_ERR(recv(s, buf, 1, MSG_DONTWAIT), EAGAIN);

    /* Half close: the other direction goes on */
    CHECK_EQ(write(c, "last", 4), 4);
    CHECK_EQ(shutdown(c, SHUT_WR), 0);
    CHECK_ERR(send(c, "x", 1, MSG_NOSIGNAL), EPIPE);
    CHECK_EQ(read_all(s, buf, sizeof(buf)), 4);
    CHECK_EQ(read(s, buf, 1), 0);
    CHECK_EQ(write(s, "answer", 6), 6);
    close(s);
    CHECK_EQ(read_all(c, buf, sizeof(buf)), 6);
    CHECK_EQ(poll1(c, POLLIN, 0), POLLIN | POLLHUP);
    close(c);
    close(l);
}

static void test_errors(void)
{
    struct sockaddr_in a, bad;
    int l = listener(&a, 5), c, s, on = 1, fd[2];
    char buf[64];

    c = socket(AF_INET, SOCK_STREAM, 0);
    CHECK_ERR(recv(c, buf, 1, 0), ENOTCONN);
    CHECK_ERR(send(c, buf, 1, MSG_NOSIGNAL), ENOTCONN);
    CHECK_ERR(shutdown(c, SHUT_WR), ENOTCONN);
    CHECK_ERR(accept(c, NULL, NULL), EINVAL);
    CHECK_ERR(bind(c, SA(&a), sizeof(a)), EADDRINUSE);
    CHECK_EQ(setsockopt(c, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on)), 0);
    CHECK_ERR(bind(c, SA(&a), sizeof(a)), EADDRINUSE);
    CHECK_ERR(connect(l, SA(&a), sizeof(a)), EOPNOTSUPP);
    bad = in(0xFFFFFFFF, 80);
    CHECK(connect(c, SA(&bad), sizeof(bad)) == -1);

    /* Refused, and the socket can try again */
    close(l);
    CHECK_ERR(connect(c, SA(&a), sizeof(a)), ECONNREFUSED);
    CHECK_ERR(connect(c, SA(&a), sizeof(a)), ECONNREFUSED);
    l = socket(AF_INET, SOCK_STREAM, 0);
    CHECK_EQ(bind(l, SA(&a), sizeof(a)), 0);
    CHECK_EQ(listen(l, 1), 0);
    CHECK_EQ(connect(c, SA(&a), sizeof(a)), 0);
    s = accept(l, NULL, NULL);
    CHECK(s >= 0);

    /* Closed with unread data: the peer gets a reset, after what it had received */
    CHECK_EQ(write(s, "data", 4), 4);
    CHECK_EQ(write(c, "never read", 10), 10);
    CHECK_EQ(poll1(s, POLLIN, 1000), POLLIN);
    close(s);
    CHECK_EQ(read(c, buf, sizeof(buf)), 4);
    CHECK_ERR(read(c, buf, sizeof(buf)), ECONNRESET);
    CHECK_EQ(read(c, buf, sizeof(buf)), 0);
    CHECK_ERR(send(c, "x", 1, MSG_NOSIGNAL), EPIPE);
    close(c);
    close(l);

    /* A linger time of zero resets too */
    tcp_pair(fd);
    CHECK_EQ(setsockopt(fd[0], SOL_SOCKET, SO_LINGER, &(struct linger) { 1, 0 }, sizeof(struct linger)), 0);
    close(fd[0]);
    CHECK_EQ(poll1(fd[1], POLLIN, 1000), POLLIN | POLLHUP | POLLERR);
    CHECK_EQ(so_error(fd[1]), ECONNRESET);
    close(fd[1]);

    /* Data for a closed end: reset */
    tcp_pair(fd);
    close(fd[0]);
    CHECK_EQ(send(fd[1], "x", 1, MSG_NOSIGNAL), 1);
    CHECK_EQ(send(fd[1], "x", 1, MSG_NOSIGNAL), -1);
    CHECK(errno == EPIPE || errno == ECONNRESET);
    close(fd[1]);
}

static void test_nonblock(void)
{
    struct sockaddr_in a;
    int l = listener(&a, 5), c, s;
    char buf[8];

    nonblock(l, 1);
    CHECK_ERR(accept(l, NULL, NULL), EAGAIN);
    c = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    CHECK_ERR(connect(c, SA(&a), sizeof(a)), EINPROGRESS);
    CHECK_EQ(poll1(c, POLLOUT, 1000), POLLOUT);
    CHECK_EQ(so_error(c), 0);
    CHECK_EQ(connect(c, SA(&a), sizeof(a)), 0);
    CHECK_ERR(connect(c, SA(&a), sizeof(a)), EISCONN);
    s = accept(l, NULL, NULL);
    CHECK(s >= 0);
    CHECK_ERR(read(c, buf, 1), EAGAIN);
    close(c);
    close(s);
    close(l);

    c = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    CHECK_ERR(connect(c, SA(&a), sizeof(a)), EINPROGRESS);
    CHECK(poll1(c, POLLOUT, 1000) & POLLERR);
    CHECK_EQ(so_error(c), ECONNREFUSED);
    close(c);
}

/* Restart of a server on the same port while old connections are in TIME_WAIT */
static void test_reuse(void)
{
    struct sockaddr_in a;
    int l, c, s, on = 1;
    char buf[8];

    l = socket(AF_INET, SOCK_STREAM, 0);
    a = in(INADDR_LOOPBACK, 0);
    CHECK_EQ(setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on)), 0);
    CHECK_EQ(bind(l, SA(&a), sizeof(a)), 0);
    CHECK_EQ(getsockname(l, SA(&a), &(socklen_t) { sizeof(a) }), 0);
    CHECK_EQ(listen(l, 5), 0);
    c = client(&a);
    s = accept(l, NULL, NULL);
    close(s);                       /* the server closes first */
    CHECK_EQ(read(c, buf, 1), 0);
    close(c);
    close(l);
    l = socket(AF_INET, SOCK_STREAM, 0);
    CHECK_ERR(bind(l, SA(&a), sizeof(a)), EADDRINUSE);
    CHECK_EQ(setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on)), 0);
    CHECK_EQ(bind(l, SA(&a), sizeof(a)), 0);
    CHECK_EQ(listen(l, 5), 0);
    c = client(&a);
    close(c);
    close(l);
}

static int sender(void *arg)
{
    int fd = *(int *) arg;

    send_pattern(fd, 3000000);
    close(fd);
    return 0;
}

static void test_bulk(void)
{
    int fd[2];
    char c;
    pid_t pid;
    long t;

    tcp_pair(fd);
    t = now_ms();
    pid = spawn(sender, &fd[0]);
    close(fd[0]);
    recv_pattern(fd[1], 3000000);
    CHECK_EQ(read(fd[1], &c, 1), 0);
    close(fd[1]);
    wait_ok(pid);
    printf("bulk: %ld KB/s\n", 3000000 / (now_ms() - t + 1));
}

/* The receiver doesn't read: the sender stops, and goes on when the window opens again */
static void test_window(void)
{
    static char buf[8192];
    size_t total = 0, got = 0;
    int fd[2], n;
    ssize_t r;

    tcp_pair(fd);
    nonblock(fd[0], 1);
    for (int i = 0; i < 3; i++) {       /* also the room made by late ACKs */
        while ((r = write(fd[0], buf, sizeof(buf))) > 0)
            total += (size_t) r;
        CHECK_EQ(errno, EAGAIN);
        usleep(300000);
    }
    CHECK(total >= 100000 && total <= 140000);
    CHECK_EQ(poll1(fd[0], POLLOUT, 0), 0);
    CHECK_EQ(ioctl(fd[0], TIOCOUTQ, &n), 0);
    CHECK(n > 0);
    while (got < total) {
        CHECK_EQ(poll1(fd[1], POLLIN, 3000), POLLIN);
        r = read(fd[1], buf, sizeof(buf));
        CHECK(r > 0);
        got += (size_t) r;
    }
    CHECK_EQ(got, total);
    CHECK_EQ(poll1(fd[0], POLLOUT, 1000), POLLOUT);
    close(fd[0]);
    close(fd[1]);
}

static void test_options(void)
{
    struct timeval tv = { 0, 200000 };
    int fd[2], v = 1;
    socklen_t len = sizeof(v);
    char buf[8];
    long t;

    tcp_pair(fd);
    CHECK_EQ(setsockopt(fd[0], IPPROTO_TCP, TCP_NODELAY, &v, sizeof(v)), 0);
    v = 0;
    CHECK_EQ(getsockopt(fd[0], IPPROTO_TCP, TCP_NODELAY, &v, &len), 0);
    CHECK_EQ(v, 1);
    CHECK_EQ(getsockopt(fd[0], IPPROTO_TCP, TCP_MAXSEG, &v, &len), 0);
    CHECK_EQ(v, 1460);
    CHECK_EQ(setsockopt(fd[0], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)), 0);
    t = now_ms();
    CHECK_ERR(read(fd[0], buf, 1), EAGAIN);
    t = now_ms() - t;
    CHECK(t >= 190 && t < 1000);

    /* Keepalive: nothing happens while the peer answers, then the connection dies */
    v = 1;
    CHECK_EQ(setsockopt(fd[1], IPPROTO_TCP, TCP_KEEPIDLE, &v, sizeof(v)), 0);
    CHECK_EQ(setsockopt(fd[1], IPPROTO_TCP, TCP_KEEPINTVL, &v, sizeof(v)), 0);
    CHECK_EQ(setsockopt(fd[1], IPPROTO_TCP, TCP_KEEPCNT, &v, sizeof(v)), 0);
    CHECK_EQ(setsockopt(fd[1], SOL_SOCKET, SO_KEEPALIVE, &v, sizeof(v)), 0);
    CHECK_EQ(poll1(fd[1], POLLIN, 2500), 0);
    netem(100, 0);
    v = poll1(fd[1], POLLIN, 4000);
    netem(0, 0);
    CHECK(v & POLLERR);
    CHECK_EQ(so_error(fd[1]), ETIMEDOUT);
    close(fd[0]);
    close(fd[1]);
}

static int echo_client(void *arg)
{
    char out[32], back[32];
    int fd = client(arg);

    for (int i = 0; i < 50; i++) {
        size_t n = (size_t) snprintf(out, sizeof(out), "%d from %d", i, (int) getpid());

        write_all(fd, out, n);
        CHECK_EQ(read_all(fd, back, n), n);
        CHECK(!memcmp(out, back, n));
    }
    close(fd);
    return 0;
}

/* One process serving several clients with poll */
static void test_server(void)
{
    struct pollfd p[9];
    struct sockaddr_in a;
    pid_t pid[8];
    char buf[256];
    int open_fds = 0, seen = 0;

    p[0].fd = listener(&a, 8);
    p[0].events = POLLIN;
    for (int i = 0; i < 8; i++) {
        p[i + 1].fd = -1;
        p[i + 1].events = POLLIN;
        pid[i] = spawn(echo_client, &a);
    }
    while (seen < 8 || open_fds > 0) {
        CHECK(poll(p, 9, 10000) > 0);
        if (p[0].revents) {
            p[++seen].fd = accept(p[0].fd, NULL, NULL);
            CHECK(p[seen].fd >= 0);
            p[seen].revents = 0;
            open_fds++;
        }
        for (int i = 1; i <= 8; i++) {
            ssize_t n;

            if (p[i].fd < 0 || !p[i].revents)
                continue;
            n = read(p[i].fd, buf, sizeof(buf));
            CHECK(n >= 0);
            if (n > 0) {
                write_all(p[i].fd, buf, (size_t) n);
                continue;
            }
            close(p[i].fd);
            p[i].fd = -1;
            open_fds--;
        }
    }
    for (int i = 0; i < 8; i++)
        wait_ok(pid[i]);
    close(p[0].fd);
}

static void reset_netem(void)
{
    netem(0, 0);
}

int main(void)
{
    atexit(reset_netem);
    test_basic();
    test_errors();
    test_nonblock();
    test_reuse();
    test_bulk();
    test_window();
    test_options();
    test_server();
    return 0;
}
