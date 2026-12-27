/* Helpers of the TCP tests */
#ifndef TESTS_NET_TCP_H
#define TESTS_NET_TCP_H

#include "net.h"
#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/tcp.h>

#define UNUSED __attribute__((unused))

static UNUSED struct sockaddr_in in(uint32_t addr, int port)
{
    struct sockaddr_in a;

    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(addr);
    a.sin_port = htons((uint16_t) port);
    return a;
}

/* Listening on 127.0.0.1, on a port chosen by the kernel */
static UNUSED int listener(struct sockaddr_in *a, int backlog)
{
    socklen_t len = sizeof(*a);
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    CHECK(fd >= 0);
    *a = in(INADDR_LOOPBACK, 0);
    CHECK_EQ(bind(fd, SA(a), sizeof(*a)), 0);
    CHECK_EQ(listen(fd, backlog), 0);
    CHECK_EQ(getsockname(fd, SA(a), &len), 0);
    return fd;
}

static UNUSED int client(const struct sockaddr_in *a)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    CHECK(fd >= 0);
    CHECK_EQ(connect(fd, SA(a), sizeof(*a)), 0);
    return fd;
}

/* Both ends of a connection */
static UNUSED void tcp_pair(int fd[2])
{
    struct sockaddr_in a;
    int l = listener(&a, 1);

    fd[0] = client(&a);
    fd[1] = accept(l, NULL, NULL);
    CHECK(fd[1] >= 0);
    close(l);
}

/* Drops and reorders the given percentages of the packets on the loopback */
static UNUSED void netem(int loss, int delay)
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

/* Writes n bytes of the pattern, in pieces of different sizes */
static UNUSED void send_pattern(int fd, size_t n)
{
    static unsigned char buf[20000];
    size_t done = 0, step = 1;

    while (done < n) {
        size_t k = step < n - done ? step : n - done;

        for (size_t i = 0; i < k; i++)
            buf[i] = PATTERN(done + i);
        write_all(fd, buf, k);
        done += k;
        step = step * 3 % 19997 + 1;
    }
}

/* Reads n bytes of the pattern */
static UNUSED void recv_pattern(int fd, size_t n)
{
    static unsigned char buf[30000];
    size_t done = 0;

    while (done < n) {
        ssize_t r = read(fd, buf, sizeof(buf));

        CHECK(r > 0);
        for (ssize_t i = 0; i < r; i++)
            if (buf[i] != PATTERN(done + (size_t) i)) {
                fprintf(stderr, "wrong byte at %lu\n", (unsigned long) (done + (size_t) i));
                exit(1);
            }
        done += (size_t) r;
    }
    CHECK_EQ(done, n);
}

#endif
