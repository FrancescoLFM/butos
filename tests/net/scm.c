/* Open files passed over AF_UNIX sockets (SCM_RIGHTS) */

#include "net.h"
#include <limits.h>
#include <sys/un.h>
#include <sys/stat.h>

/* Sends data with n descriptors: the result of sendmsg */
static ssize_t send_fds(int s, const char *data, size_t len, const int *fds, int n)
{
    char control[CMSG_SPACE(sizeof(int) * SCM_MAX_FD)] __attribute__((aligned(4)));
    struct iovec iov = { (void *) data, len };
    struct msghdr m;
    struct cmsghdr *c;

    memset(&m, 0, sizeof(m));
    m.msg_iov = &iov;
    m.msg_iovlen = 1;
    m.msg_control = control;
    m.msg_controllen = CMSG_SPACE(sizeof(int) * (size_t) n);
    c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(int) * (size_t) n);
    memcpy(CMSG_DATA(c), fds, sizeof(int) * (size_t) n);
    return sendmsg(s, &m, 0);
}

static int last_flags;

/* Receives up to len bytes and max descriptors: *n is how many came */
static ssize_t recv_fds(int s, char *data, size_t len, int *fds, int max, int *n, int flags)
{
    char control[CMSG_SPACE(sizeof(int) * SCM_MAX_FD)] __attribute__((aligned(4)));
    struct iovec iov = { data, len };
    struct msghdr m;
    struct cmsghdr *c;
    ssize_t r;

    memset(&m, 0, sizeof(m));
    m.msg_iov = &iov;
    m.msg_iovlen = 1;
    m.msg_control = control;
    m.msg_controllen = max ? CMSG_LEN(sizeof(int) * (size_t) max) : 0;
    r = recvmsg(s, &m, flags);
    *n = 0;
    last_flags = m.msg_flags;
    c = r < 0 ? NULL : CMSG_FIRSTHDR(&m);
    if (c != NULL) {
        CHECK_EQ(c->cmsg_level, SOL_SOCKET);
        CHECK_EQ(c->cmsg_type, SCM_RIGHTS);
        *n = (int) ((c->cmsg_len - CMSG_LEN(0)) / sizeof(int));
        memcpy(fds, CMSG_DATA(c), sizeof(int) * (size_t) *n);
        CHECK(CMSG_NXTHDR(&m, c) == NULL);
    }
    return r;
}

/* Lowest free descriptor: tells whether something was left open */
static int next_fd(void)
{
    int fd = open("/dev/null", O_RDONLY);

    CHECK(fd >= 0);
    close(fd);
    return fd;
}

/* The other end of the pipe is closed everywhere */
static void check_closed(int rfd)
{
    char c;

    CHECK(poll1(rfd, POLLIN, 1000) & POLLHUP);
    CHECK_EQ(read(rfd, &c, 1), 0);
}

static int passer(void *arg)
{
    int s = *(int *) arg, fd = open("/tmp/scmfile", O_RDWR | O_CREAT | O_TRUNC, 0600);

    CHECK(fd >= 0);
    write_all(fd, "from the child", 14);
    CHECK_EQ(unlink("/tmp/scmfile"), 0);
    CHECK_EQ(lseek(fd, 5, SEEK_SET), 5);
    CHECK_EQ(send_fds(s, "f", 1, &fd, 1), 1);
    return 0;
}

static void test_stream(void)
{
    int sv[2], p[2], q[2], got[4], n, before = next_fd();
    char data[64];
    pid_t pid;

    CHECK_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);

    /* From another process that is over: same offset, and the file has no name anymore */
    pid = spawn(passer, &sv[1]);
    wait_ok(pid);
    CHECK_EQ(recv_fds(sv[0], data, sizeof(data), got, 4, &n, 0), 1);
    CHECK_EQ(n, 1);
    CHECK_EQ(read(got[0], data, sizeof(data)), 9);
    CHECK_EQ(memcmp(data, "the child", 9), 0);
    CHECK_EQ(fcntl(got[0], F_GETFD), 0);
    close(got[0]);

    /* Only with their bytes: neither with those before nor with the next ones */
    CHECK_EQ(pipe(p), 0);
    CHECK_EQ(pipe(q), 0);
    write_all(sv[1], "aaa", 3);
    CHECK_EQ(send_fds(sv[1], "bbbb", 4, &p[1], 1), 4);
    write_all(sv[1], "cc", 2);
    CHECK_EQ(send_fds(sv[1], "d", 1, q, 2), 1);
    close(p[1]);
    CHECK_EQ(recv_fds(sv[0], data, sizeof(data), got, 4, &n, 0), 3);
    CHECK_EQ(n, 0);
    CHECK_EQ(recv_fds(sv[0], data, 2, got, 4, &n, MSG_PEEK), 2);
    CHECK_EQ(n, 1);
    close(got[0]);
    CHECK_EQ(recv_fds(sv[0], data, 2, got, 4, &n, MSG_CMSG_CLOEXEC), 2);
    CHECK_EQ(n, 1);
    CHECK_EQ(memcmp(data, "bb", 2), 0);
    CHECK_EQ(fcntl(got[0], F_GETFD), FD_CLOEXEC);
    CHECK_EQ(write(got[0], "x", 1), 1);
    CHECK_EQ(read(p[0], data, 2), 1);
    close(got[0]);
    check_closed(p[0]);
    CHECK_EQ(recv_fds(sv[0], data, sizeof(data), got, 4, &n, 0), 4);
    CHECK_EQ(n, 0);
    CHECK_EQ(memcmp(data, "bbcc", 4), 0);
    /* Room for one of two */
    CHECK_EQ(recv_fds(sv[0], data, sizeof(data), got, 1, &n, 0), 1);
    CHECK_EQ(n, 1);
    CHECK(last_flags & MSG_CTRUNC);
    close(got[0]);

    /* Nobody asked for them: closed */
    CHECK_EQ(send_fds(sv[1], "e", 1, &q[1], 1), 1);
    close(q[1]);
    CHECK_EQ(read(sv[0], data, sizeof(data)), 1);
    check_closed(q[0]);
    close(q[0]);
    close(p[0]);

    /* Closed with the socket they were waiting in */
    CHECK_EQ(pipe(p), 0);
    CHECK_EQ(send_fds(sv[1], "f", 1, &p[1], 1), 1);
    close(p[1]);
    close(sv[0]);
    check_closed(p[0]);
    CHECK_ERR(send_fds(sv[1], "g", 1, &p[0], 1), ECONNRESET);
    close(p[0]);
    close(sv[1]);
    CHECK_EQ(next_fd(), before);
}

static void test_errors(void)
{
    char control[64] __attribute__((aligned(4))) = { 0 };
    struct cmsghdr *c = (struct cmsghdr *) control;
    struct msghdr m;
    int sv[2], bad[2] = { 0, 60 }, many[SCM_MAX_FD], got[SCM_MAX_FD], u, n, before = next_fd(), first, last;
    char data[8];

    CHECK_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, sv), 0);
    CHECK_ERR(send_fds(sv[0], "x", 1, bad, 2), EBADF);
    CHECK_ERR(recv(sv[1], data, 1, MSG_DONTWAIT), EAGAIN);
    memset(&m, 0, sizeof(m));
    m.msg_control = control;
    m.msg_controllen = CMSG_LEN(sizeof(int));
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = 99;
    c->cmsg_len = m.msg_controllen;
    CHECK_ERR(sendmsg(sv[0], &m, 0), EINVAL);
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = 1000;
    CHECK_ERR(sendmsg(sv[0], &m, 0), EINVAL);
    c->cmsg_len = 3;
    CHECK_ERR(sendmsg(sv[0], &m, 0), EINVAL);
    u = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK_ERR(send_fds(u, "x", 1, bad, 1), EOPNOTSUPP);
    close(u);

    /* Datagrams, one of them empty, and more descriptors than the table can hold */
    for (int i = 0; i < SCM_MAX_FD; i++)
        many[i] = sv[0];
    CHECK_EQ(send_fds(sv[0], "", 0, many, 1), 0);
    CHECK_EQ(send_fds(sv[0], "yy", 2, many, SCM_MAX_FD), 2);
    CHECK_EQ(recv_fds(sv[1], data, 8, got, 4, &n, 0), 0);
    CHECK_EQ(n, 1);
    close(got[0]);
    first = last = dup(sv[0]);
    while (last < OPEN_MAX - 50)
        last = dup(sv[0]);
    CHECK_EQ(recv_fds(sv[1], data, 8, got, SCM_MAX_FD, &n, 0), 2);
    CHECK(n > 40 && n < SCM_MAX_FD);
    CHECK(last_flags & MSG_CTRUNC);
    while (last >= first)
        close(last--);
    while (n > 0)
        close(got[--n]);
    close(sv[0]);
    close(sv[1]);
    CHECK_EQ(next_fd(), before);
}

/* Sockets that can only be reached from their own queues. Every one also holds a pipe,
   which tells when it's freed */
static void test_cycles(void)
{
    int sv[2], other[2], p[2], fds[3], s, l, before = next_fd();
    struct sockaddr_un a = { AF_UNIX, "" };

    /* In its own queue */
    CHECK_EQ(pipe(p), 0);
    CHECK_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
    fds[0] = sv[1];
    fds[1] = p[1];
    CHECK_EQ(send_fds(sv[0], "x", 1, fds, 2), 1);
    close(p[1]);
    close(sv[1]);
    CHECK_EQ(poll1(p[0], POLLIN, 0), 0);
    close(sv[0]);
    check_closed(p[0]);
    close(p[0]);

    /* Each in the queue of the other one; noticed when something else is closed */
    CHECK_EQ(pipe(p), 0);
    CHECK_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, sv), 0);
    fds[0] = sv[0];
    fds[1] = p[1];
    CHECK_EQ(send_fds(sv[0], "x", 1, fds, 2), 1);
    fds[0] = sv[1];
    CHECK_EQ(send_fds(sv[1], "x", 1, fds, 2), 1);
    close(p[1]);
    close(sv[0]);
    CHECK_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, other), 0);
    close(other[0]);
    CHECK_EQ(poll1(p[0], POLLIN, 0), 0);        /* sv[1] can still be read */
    close(sv[1]);
    close(other[1]);
    check_closed(p[0]);
    close(p[0]);

    /* In a connection waiting to be accepted by the socket that was sent */
    CHECK_EQ(pipe(p), 0);
    strcpy(a.sun_path + 1, "scm-test");
    l = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK_EQ(bind(l, SA(&a), sizeof(a)), 0);
    CHECK_EQ(listen(l, 1), 0);
    s = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK_EQ(connect(s, SA(&a), sizeof(a)), 0);
    fds[0] = l;
    fds[1] = p[1];
    CHECK_EQ(send_fds(s, "x", 1, fds, 2), 1);
    close(p[1]);
    close(l);
    CHECK_EQ(poll1(p[0], POLLIN, 0), 0);
    close(s);
    check_closed(p[0]);
    close(p[0]);
    CHECK_EQ(next_fd(), before);
}

/* Sockets inside sockets, a thousand deep, freed together; and the limit of the system */
static void test_chain(void)
{
    int prev[2], sv[2], p[2], fds[SCM_MAX_FD], n = 0;

    CHECK_EQ(pipe(p), 0);
    CHECK_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, prev), 0);
    CHECK_EQ(send_fds(prev[0], "x", 1, &p[1], 1), 1);
    close(p[1]);
    for (int i = 0; i < 400; i++) {
        CHECK_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
        CHECK_EQ(send_fds(sv[0], "x", 1, prev, 2), 1);
        close(prev[0]);
        close(prev[1]);
        prev[0] = sv[0];
        prev[1] = sv[1];
    }
    CHECK_EQ(poll1(p[0], POLLIN, 0), 0);
    close(prev[0]);
    close(prev[1]);
    check_closed(p[0]);
    close(p[0]);

    CHECK_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
    for (int i = 0; i < SCM_MAX_FD; i++)
        fds[i] = 0;
    while (send_fds(sv[0], "x", 1, fds, SCM_MAX_FD) == 1)
        n++;
    CHECK_EQ(errno, ETOOMANYREFS);
    CHECK_EQ(n, 16);
    close(sv[1]);
    close(sv[0]);
    CHECK_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
    CHECK_EQ(send_fds(sv[0], "x", 1, fds, 1), 1);
    close(sv[0]);
    close(sv[1]);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    test_stream();
    test_errors();
    test_cycles();
    test_chain();
    return 0;
}
