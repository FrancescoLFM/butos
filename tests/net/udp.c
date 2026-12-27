/* UDP over the loopback interface: addresses, errors, broadcast, fragmentation, packet loss */

#include "net.h"
#include <arpa/inet.h>
#include <net/if.h>

static struct sockaddr_in in(uint32_t addr, int port)
{
    struct sockaddr_in a;

    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(addr);
    a.sin_port = htons((uint16_t) port);
    return a;
}

/* Socket bound to 127.0.0.1 on a port chosen by the kernel */
static int bound(struct sockaddr_in *a)
{
    socklen_t len = sizeof(*a);
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    CHECK(fd >= 0);
    *a = in(INADDR_LOOPBACK, 0);
    CHECK_EQ(bind(fd, SA(a), sizeof(*a)), 0);
    CHECK_EQ(getsockname(fd, SA(a), &len), 0);
    CHECK_EQ(len, sizeof(*a));
    CHECK(ntohs(a->sin_port) >= 32768);
    return fd;
}

static void test_basic(void)
{
    struct sockaddr_in a, b, from, bad;
    socklen_t len = sizeof(from);
    char buf[64];
    int s = bound(&a), c = bound(&b), d, n, val;

    CHECK_ERR(send(c, "x", 1, 0), EDESTADDRREQ);
    CHECK_EQ(poll1(s, POLLIN | POLLOUT, 0), POLLOUT);
    CHECK_EQ(sendto(c, "hello", 5, 0, SA(&a), sizeof(a)), 5);
    CHECK_EQ(poll1(s, POLLIN, 0), POLLIN);
    CHECK_EQ(ioctl(s, FIONREAD, &n), 0);
    CHECK_EQ(n, 5);
    CHECK_EQ(recvfrom(s, buf, sizeof(buf), MSG_PEEK, SA(&from), &len), 5);
    CHECK_EQ(from.sin_port, b.sin_port);
    CHECK_EQ(ntohl(from.sin_addr.s_addr), INADDR_LOOPBACK);
    CHECK_EQ(recv(s, buf, 3, MSG_TRUNC), 5);
    CHECK_ERR(recv(s, buf, 3, MSG_DONTWAIT), EAGAIN);

    /* Connected: only that peer gets through */
    CHECK_EQ(connect(c, SA(&a), sizeof(a)), 0);
    CHECK_EQ(send(c, "", 0, 0), 0);
    CHECK_EQ(recv(s, buf, sizeof(buf), 0), 0);
    d = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK_EQ(sendto(d, "stranger", 8, 0, SA(&b), sizeof(b)), 8);
    CHECK_ERR(recv(c, buf, sizeof(buf), MSG_DONTWAIT), EAGAIN);
    CHECK_EQ(sendto(s, "peer", 4, 0, SA(&b), sizeof(b)), 4);
    CHECK_EQ(recv(c, buf, sizeof(buf), 0), 4);

    /* Address errors */
    CHECK_ERR(bind(d, SA(&a), sizeof(a)), EINVAL);
    close(d);
    d = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK_ERR(bind(d, SA(&a), sizeof(a)), EADDRINUSE);
    bad = in(0x01020304, 0);
    CHECK_ERR(bind(d, SA(&bad), sizeof(bad)), EADDRNOTAVAIL);
    CHECK_ERR(bind(d, SA(&bad), 4), EINVAL);
    bad.sin_family = AF_UNIX;
    CHECK_ERR(connect(d, SA(&bad), sizeof(bad)), EAFNOSUPPORT);
    CHECK_ERR(listen(d, 1), EOPNOTSUPP);

    /* Nobody listens: the next call of a connected socket reports it */
    close(s);
    CHECK_EQ(send(c, "x", 1, 0), 1);
    CHECK(poll1(c, POLLIN, 1000) & POLLERR);
    len = sizeof(val);
    CHECK_EQ(getsockopt(c, SOL_SOCKET, SO_ERROR, &val, &len), 0);
    CHECK_EQ(val, ECONNREFUSED);
    CHECK_EQ(send(c, "x", 1, 0), 1);
    CHECK_ERR(recv(c, buf, sizeof(buf), 0), ECONNREFUSED);

    val = 5;
    CHECK_EQ(setsockopt(c, IPPROTO_IP, IP_TTL, &val, sizeof(val)), 0);
    val = 0;
    CHECK_EQ(getsockopt(c, IPPROTO_IP, IP_TTL, &val, &len), 0);
    CHECK_EQ(val, 5);
    close(c);
    close(d);
}

static void test_broadcast(void)
{
    struct sockaddr_in a = in(INADDR_ANY, 9999), to = in(0x7FFFFFFF, 9999);
    int r[2], s, on = 1;
    char buf[8];

    for (int i = 0; i < 2; i++) {
        r[i] = socket(AF_INET, SOCK_DGRAM, 0);
        CHECK_EQ(setsockopt(r[i], SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on)), 0);
        CHECK_EQ(bind(r[i], SA(&a), sizeof(a)), 0);
    }
    s = socket(AF_INET, SOCK_DGRAM, 0);
    CHECK_EQ(setsockopt(s, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on)), 0);
    CHECK_EQ(sendto(s, "all", 3, 0, SA(&to), sizeof(to)), 3);
    for (int i = 0; i < 2; i++) {
        CHECK_EQ(recv(r[i], buf, sizeof(buf), MSG_DONTWAIT), 3);
        close(r[i]);
    }
    close(s);
}

static void netem(int loss, int delay)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct ifreq ifr;

    memset(&ifr, 0, sizeof(ifr));
    strcpy(ifr.ifr_name, "lo");
    ifr.ifr_netem[0] = loss;
    ifr.ifr_netem[1] = delay;
    CHECK_EQ(ioctl(fd, SIOCSIFNETEM, &ifr), 0);
    close(fd);
}

static void test_fragments(void)
{
    static unsigned char out[65535], back[65535];
    static const int sizes[] = { 1, 1472, 1473, 2960, 2961, 9000, 65507 };
    struct sockaddr_in a;
    int s = bound(&a), c = socket(AF_INET, SOCK_DGRAM, 0), got = 0;

    for (size_t i = 0; i < sizeof(out); i++)
        out[i] = PATTERN(i);
    CHECK_EQ(connect(c, SA(&a), sizeof(a)), 0);
    /* The second time fragments arrive out of order (waiting for the last delayed one) */
    for (int pass = 0; pass < 2; pass++) {
        for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
            CHECK_EQ(send(c, out, (size_t) sizes[i], 0), sizes[i]);
            memset(back, 0, sizeof(back));
            CHECK_EQ(poll1(s, POLLIN, 1000), POLLIN);
            CHECK_EQ(recv(s, back, sizeof(back), 0), sizes[i]);
            CHECK(!memcmp(out, back, (size_t) sizes[i]));
        }
        netem(0, 40);
    }
    CHECK_ERR(send(c, out, 65508, 0), EMSGSIZE);

    /* Lost packets are lost, those that arrive are whole */
    netem(10, 0);
    for (int i = 0; i < 100; i++) {
        CHECK_EQ(send(c, out, 4000, 0), 4000);
        if (recv(s, back, sizeof(back), MSG_DONTWAIT) == 4000) {
            CHECK(!memcmp(out, back, 4000));
            got++;
        }
    }
    netem(0, 0);
    CHECK(got > 20 && got < 100);
    close(s);
    close(c);
}

static void on_exit_reset(void)
{
    netem(0, 0);
}

int main(void)
{
    atexit(on_exit_reset);
    test_basic();
    test_broadcast();
    test_fragments();
    return 0;
}
