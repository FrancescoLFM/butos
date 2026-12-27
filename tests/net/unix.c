/* AF_UNIX: socketpair, named and abstract streams, datagrams, errors, poll */

#include "net.h"
#include <sys/un.h>
#include <sys/stat.h>

#define BULK (300 * 1024)

static struct sockaddr_un addr(const char *path)
{
    struct sockaddr_un a;

    memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX;
    strcpy(a.sun_path, path);
    return a;
}

static int bulk_writer(void *arg)
{
    int fd = *(int *) arg;
    static unsigned char buf[BULK];

    for (int i = 0; i < BULK; i++)
        buf[i] = PATTERN(i);
    write_all(fd, buf, BULK);
    return shutdown(fd, SHUT_WR) ? 1 : 0;
}

static void test_pair(void)
{
    int sv[2];
    char buf[64];
    static unsigned char bulk[BULK + 1];
    struct stat st;
    struct iovec iov[2] = { { "ab", 2 }, { "cde", 3 } };
    pid_t pid;

    CHECK_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
    CHECK_EQ(fstat(sv[0], &st), 0);
    CHECK(S_ISSOCK(st.st_mode));
    CHECK_EQ(poll1(sv[0], POLLIN | POLLOUT, 0), POLLOUT);
    CHECK_EQ(write(sv[0], "hello", 5), 5);
    CHECK_EQ(poll1(sv[1], POLLIN, 0), POLLIN);
    CHECK_EQ(recv(sv[1], buf, sizeof(buf), MSG_PEEK), 5);
    CHECK_EQ(read(sv[1], buf, 2), 2);
    CHECK_EQ(read(sv[1], buf + 2, 60), 3);
    CHECK(!memcmp(buf, "hello", 5));
    CHECK_ERR(recv(sv[1], buf, 1, MSG_DONTWAIT), EAGAIN);
    CHECK_EQ(writev(sv[1], iov, 2), 5);
    CHECK_EQ(recv(sv[0], buf, 5, MSG_WAITALL), 5);
    CHECK(!memcmp(buf, "abcde", 5));
    CHECK_ERR(lseek(sv[0], 0, SEEK_SET), ESPIPE);

    /* More than the buffer holds, then the half close is seen as EOF */
    pid = spawn(bulk_writer, &sv[1]);
    CHECK_EQ(recv(sv[0], bulk, 100000, MSG_WAITALL), 100000);
    CHECK_EQ(read_all(sv[0], bulk + 100000, sizeof(bulk) - 100000), BULK - 100000);
    for (int i = 0; i < BULK; i++)
        CHECK(bulk[i] == PATTERN(i));
    wait_ok(pid);
    CHECK_ERR(send(sv[1], "x", 1, MSG_NOSIGNAL), EPIPE);
    CHECK_EQ(write(sv[0], "back", 4), 4);
    CHECK_EQ(read(sv[1], buf, 64), 4);

    /* The other end goes away */
    close(sv[1]);
    CHECK(poll1(sv[0], POLLIN, 0) & POLLHUP);
    CHECK_EQ(read(sv[0], buf, 1), 0);
    signal(SIGPIPE, SIG_IGN);
    CHECK_ERR(write(sv[0], "x", 1), EPIPE);
    signal(SIGPIPE, SIG_DFL);
    close(sv[0]);
}

static int client(void *arg)
{
    struct sockaddr_un a = addr(arg);
    char buf[16];
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);

    CHECK(fd >= 0);
    CHECK_EQ(connect(fd, SA(&a), sizeof(a)), 0);
    CHECK_ERR(connect(fd, SA(&a), sizeof(a)), EISCONN);
    CHECK_EQ(write(fd, "ping", 4), 4);
    CHECK_EQ(read(fd, buf, sizeof(buf)), 4);
    CHECK(!memcmp(buf, "pong", 4));
    return 0;
}

static void test_named(void)
{
    char path[64], buf[16];
    struct sockaddr_un a, b;
    socklen_t len = sizeof(b);
    struct stat st;
    int l, c, c2, val;
    pid_t pid;

    snprintf(path, sizeof(path), "/tmp/unix.%d", (int) getpid());
    a = addr(path);
    c = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK_ERR(connect(c, SA(&a), sizeof(a)), ENOENT);
    CHECK_ERR(write(c, "x", 1), ENOTCONN);

    l = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    CHECK_EQ(fcntl(l, F_GETFD), FD_CLOEXEC);
    CHECK_ERR(listen(l, 1), EINVAL);
    CHECK_EQ(bind(l, SA(&a), SUN_LEN(&a)), 0);
    CHECK_EQ(stat(path, &st), 0);
    CHECK(S_ISSOCK(st.st_mode));
    CHECK_ERR(open(path, O_RDWR), ENXIO);
    CHECK_ERR(connect(c, SA(&a), sizeof(a)), ECONNREFUSED);
    CHECK_EQ(listen(l, 1), 0);
    CHECK_EQ(getsockname(l, SA(&b), &len), 0);
    CHECK_EQ(strcmp(b.sun_path, path), 0);
    CHECK_EQ(poll1(l, POLLIN, 0), 0);
    CHECK_EQ(fcntl(l, F_SETFL, O_NONBLOCK), 0);
    CHECK_ERR(accept(l, NULL, NULL), EAGAIN);
    CHECK_EQ(fcntl(l, F_SETFL, 0), 0);

    c2 = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK_ERR(bind(c2, SA(&a), sizeof(a)), EADDRINUSE);
    close(c2);

    pid = spawn(client, path);
    c2 = accept4(l, NULL, NULL, SOCK_NONBLOCK);
    CHECK(c2 >= 0);
    CHECK(fcntl(c2, F_GETFL) & O_NONBLOCK);
    CHECK_EQ(poll1(c2, POLLIN, 2000), POLLIN);
    CHECK_EQ(read(c2, buf, sizeof(buf)), 4);
    CHECK_EQ(write(c2, "pong", 4), 4);
    wait_ok(pid);
    close(c2);

    /* Backlog of 1: the second connection has to wait */
    CHECK_EQ(connect(c, SA(&a), sizeof(a)), 0);
    c2 = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
    CHECK_ERR(connect(c2, SA(&a), sizeof(a)), EAGAIN);
    /* Closing the listener resets what was not accepted */
    close(l);
    CHECK_ERR(read(c, buf, 1), ECONNRESET);
    CHECK_ERR(connect(c2, SA(&a), sizeof(a)), ECONNREFUSED);
    close(c);
    close(c2);
    CHECK_EQ(unlink(path), 0);

    /* Abstract name: no file, gone with the socket */
    memset(&a, 0, sizeof(a));
    a.sun_family = AF_UNIX;
    memcpy(a.sun_path, "\0abc", 4);
    l = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK_EQ(bind(l, SA(&a), 6), 0);
    CHECK_EQ(listen(l, 5), 0);
    c = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK_ERR(connect(c, SA(&a), 5), ECONNREFUSED);
    CHECK_EQ(connect(c, SA(&a), 6), 0);
    len = sizeof(val);
    CHECK_EQ(getsockopt(c, SOL_SOCKET, SO_TYPE, &val, &len), 0);
    CHECK_EQ(val, SOCK_STREAM);
    close(l);
    l = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK_EQ(bind(l, SA(&a), 6), 0);
    close(l);
    close(c);
}

static void test_dgram(void)
{
    struct sockaddr_un a = addr("/tmp/unix.dg"), b;
    struct timeval tv = { 0, 100000 };
    struct iovec iov[2] = { { "one", 3 }, { "two", 3 } };
    struct msghdr msg;
    char buf[64], big[4096];
    socklen_t len = sizeof(b);
    int s, c, sv[2], n;
    long t;

    unlink(a.sun_path);
    s = socket(AF_UNIX, SOCK_DGRAM, 0);
    c = socket(AF_UNIX, SOCK_DGRAM, 0);
    CHECK_EQ(bind(s, SA(&a), sizeof(a)), 0);
    CHECK_ERR(send(c, "x", 1, 0), ENOTCONN);
    CHECK_EQ(sendto(c, "first", 5, 0, SA(&a), sizeof(a)), 5);
    CHECK_EQ(sendto(c, "", 0, 0, SA(&a), sizeof(a)), 0);
    CHECK_EQ(connect(c, SA(&a), sizeof(a)), 0);
    memset(&msg, 0, sizeof(msg));
    msg.msg_iov = iov;
    msg.msg_iovlen = 2;
    CHECK_EQ(sendmsg(c, &msg, 0), 6);

    /* Message boundaries, an empty message, truncation */
    CHECK_EQ(recvfrom(s, buf, sizeof(buf), 0, SA(&b), &len), 5);
    CHECK_EQ(len, 0);           /* the sender has no name */
    CHECK_EQ(recv(s, buf, sizeof(buf), 0), 0);
    CHECK_EQ(recv(s, buf, 2, MSG_PEEK | MSG_TRUNC), 6);
    iov[0].iov_base = buf;
    iov[0].iov_len = 4;
    msg.msg_iovlen = 1;
    CHECK_EQ(recvmsg(s, &msg, 0), 4);
    CHECK_EQ(msg.msg_flags, MSG_TRUNC);
    CHECK(!memcmp(buf, "onet", 4));

    /* Receive timeout */
    CHECK_EQ(setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)), 0);
    t = now_ms();
    CHECK_ERR(recv(s, buf, sizeof(buf), 0), EAGAIN);
    t = now_ms() - t;
    CHECK(t >= 80 && t < 1000);

    /* Flow control of a full queue */
    memset(big, 'x', sizeof(big));
    for (n = 0; send(c, big, sizeof(big), MSG_DONTWAIT) == sizeof(big); n++)
        CHECK(n < 1000);
    CHECK_EQ(errno, EAGAIN);
    CHECK(n > 4);
    CHECK_EQ(poll1(c, POLLOUT, 0), 0);
    for (int i = 0; i < n / 2; i++)
        CHECK_EQ(recv(s, big, sizeof(big), 0), sizeof(big));
    CHECK_EQ(poll1(c, POLLOUT, 0), POLLOUT);
    close(s);
    CHECK_ERR(send(c, "x", 1, 0), ECONNRESET);
    CHECK_ERR(sendto(c, "x", 1, 0, SA(&a), sizeof(a)), ECONNREFUSED);
    close(c);
    unlink(a.sun_path);

    CHECK_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, sv), 0);
    CHECK_EQ(write(sv[0], "a", 1), 1);
    CHECK_EQ(write(sv[0], "b", 1), 1);
    CHECK_EQ(read(sv[1], buf, sizeof(buf)), 1);
    CHECK_EQ(read(sv[1], buf, sizeof(buf)), 1);
    CHECK_EQ(buf[0], 'b');
    close(sv[0]);
    close(sv[1]);
}

/* Who is on the other side */
static void test_cred(void)
{
    struct sockaddr_un sa = { .sun_family = AF_UNIX, .sun_path = "\0cred" };
    struct ucred cr;
    socklen_t len = sizeof(cr);
    int l = socket(AF_UNIX, SOCK_STREAM, 0), c, s, st, sv[2];
    uid_t uid;
    gid_t gid;
    pid_t pid;
    char ch;

    CHECK_EQ(getsockopt(l, SOL_SOCKET, SO_PEERCRED, &cr, &len), 0);
    CHECK(cr.pid == 0 && cr.uid == (uid_t) -1 && cr.gid == (gid_t) -1);
    CHECK_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, sv), 0);
    CHECK_EQ(getsockopt(sv[1], SOL_SOCKET, SO_PEERCRED, &cr, &len), 0);
    CHECK(len == sizeof(cr) && cr.pid == getpid() && cr.uid == getuid() && cr.gid == getgid());
    close(sv[0]);
    close(sv[1]);
    CHECK_EQ(bind(l, (struct sockaddr *) &sa, 7), 0);
    CHECK_EQ(listen(l, 1), 0);
    pid = fork();
    if (pid == 0) {
        c = socket(AF_UNIX, SOCK_STREAM, 0);
        if (setgid(1235) || setuid(1234) || connect(c, (struct sockaddr *) &sa, 7))
            _exit(1);
        if (getsockopt(c, SOL_SOCKET, SO_PEERCRED, &cr, &len) || cr.pid != getppid() || cr.uid != 0)
            _exit(2);
        _exit(read(c, &ch, 1) != 1);
    }
    s = accept(l, NULL, NULL);
    CHECK(s >= 0);
    CHECK_EQ(getsockopt(s, SOL_SOCKET, SO_PEERCRED, &cr, &len), 0);
    CHECK(cr.pid == pid && cr.uid == 1234 && cr.gid == 1235);
    CHECK_EQ(getpeereid(s, &uid, &gid), 0);
    CHECK(uid == 1234 && gid == 1235);
    CHECK_EQ(write(s, "x", 1), 1);
    CHECK_EQ(waitpid(pid, &st, 0), pid);
    CHECK_EQ(st, 0);
    close(s);
    close(l);
}

static void test_errors(void)
{
    int *volatile bad = (int *) 16;     /* unmapped; volatile: hidden from the compiler */
    int fds[2], val = 0, i;
    socklen_t len = sizeof(val);

    CHECK_ERR(socket(77, SOCK_STREAM, 0), EAFNOSUPPORT);
    CHECK_ERR(socket(AF_UNIX, 9, 0), ESOCKTNOSUPPORT);
    CHECK_ERR(socket(AF_UNIX, SOCK_STREAM, 5), EPROTONOSUPPORT);
    CHECK_ERR(listen(99, 1), EBADF);
    CHECK_EQ(pipe(fds), 0);
    CHECK_ERR(listen(fds[0], 1), ENOTSOCK);
    CHECK_ERR(socketpair(AF_UNIX, SOCK_STREAM, 0, bad), EFAULT);
    CHECK_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
    CHECK_ERR(send(fds[0], bad, 10, 0), EFAULT);
    CHECK_ERR(getsockopt(fds[0], SOL_SOCKET, 9999, &val, &len), ENOPROTOOPT);
    /* Descriptors run out: the half made pair must not leak */
    for (i = 0; socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0; i++)
        ;
    CHECK_EQ(errno, EMFILE);
    CHECK(i > 20);
}

int main(void)
{
    test_pair();
    test_named();
    test_dgram();
    test_cred();
    test_errors();
    return 0;
}
