/* Helpers shared by the network tools (header only) */
#ifndef NETUTIL_H
#define NETUTIL_H

#include <arpa/inet.h>
#include <err.h>
#include <errno.h>
#include <net/if.h>
#include <net/route.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define NU_UNUSED __attribute__((unused))

static NU_UNUSED void set_in(struct sockaddr *sa, in_addr_t addr)
{
    struct sockaddr_in *sin = (struct sockaddr_in *) sa;

    memset(sin, 0, sizeof(*sin));
    sin->sin_family = AF_INET;
    sin->sin_addr.s_addr = addr;
}

static NU_UNUSED in_addr_t get_in(const struct sockaddr *sa)
{
    return ((const struct sockaddr_in *) sa)->sin_addr.s_addr;
}

/* Dotted address, or the end of the program */
static NU_UNUSED in_addr_t parse_addr(const char *s)
{
    struct in_addr a;

    if (!inet_aton(s, &a))
        errx(1, "%s: not an IPv4 address", s);
    return a.s_addr;
}

static NU_UNUSED in_addr_t mask_of_bits(int bits)
{
    return bits ? htonl(0xFFFFFFFFu << (32 - bits)) : 0;
}

/* "a.b.c.d[/bits]": sets *mask only if the length is there */
static NU_UNUSED in_addr_t parse_prefix(const char *s, in_addr_t *mask)
{
    char buf[64], *slash, *end;
    long bits;

    snprintf(buf, sizeof(buf), "%s", s);
    slash = strchr(buf, '/');
    if (slash != NULL) {
        *slash++ = '\0';
        bits = strtol(slash, &end, 10);
        if (*slash == '\0' || *end != '\0' || bits < 0 || bits > 32)
            errx(1, "%s: invalid prefix length", s);
        *mask = mask_of_bits((int) bits);
    }
    return parse_addr(buf);
}

/* ioctl on an interface: 0, or -1 with errno */
static NU_UNUSED int if_ioctl(int fd, int req, const char *name, struct ifreq *ifr)
{
    memset(ifr->ifr_name, 0, IFNAMSIZ);
    strncpy(ifr->ifr_name, name, IFNAMSIZ - 1);
    return ioctl(fd, req, ifr);
}

static NU_UNUSED int if_set_addr(int fd, int req, const char *name, in_addr_t addr)
{
    struct ifreq ifr;

    set_in(&ifr.ifr_addr, addr);
    return if_ioctl(fd, req, name, &ifr);
}

static NU_UNUSED int route_change(int fd, int req, in_addr_t dst, in_addr_t mask, in_addr_t gw, const char *dev)
{
    struct rtentry rt;

    memset(&rt, 0, sizeof(rt));
    set_in(&rt.rt_dst, dst);
    set_in(&rt.rt_genmask, mask);
    set_in(&rt.rt_gateway, gw);
    rt.rt_flags = RTF_UP | (gw ? RTF_GATEWAY : 0) | (mask == 0xFFFFFFFFu ? RTF_HOST : 0);
    rt.rt_dev = (char *) dev;
    return ioctl(fd, req, &rt);
}

/* Address of a host, by name or in numbers, or the end of the program with the given status */
static NU_UNUSED in_addr_t resolve(const char *host, int status)
{
    struct addrinfo hints, *ai;
    in_addr_t addr;
    int e;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    e = getaddrinfo(host, NULL, &hints, &ai);
    if (e)
        errx(status, "%s: %s", host, gai_strerror(e));
    addr = get_in(ai->ai_addr);
    freeaddrinfo(ai);
    return addr;
}

/* Limits of the time a blocking operation of a socket takes, connect included (0: none) */
static NU_UNUSED void set_timeout(int fd, int secs)
{
    struct timeval tv = { secs, 0 };

    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Connects to a host and service, trying all its addresses: the socket, or -1 after
   storing the reason in *why */
static NU_UNUSED int net_connect(const char *host, const char *service, int type, int secs, const char **why)
{
    struct addrinfo hints, *list, *ai;
    int fd = -1, e;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = type;
    e = getaddrinfo(host, service, &hints, &list);
    if (e) {
        *why = gai_strerror(e);
        return -1;
    }
    for (ai = list; ai != NULL && fd < 0; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            *why = strerror(errno);
            break;
        }
        set_timeout(fd, secs);
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) < 0) {
            /* What a blocking connect gives when SO_SNDTIMEO expires */
            *why = strerror(errno == EINPROGRESS ? ETIMEDOUT : errno);
            close(fd);
            fd = -1;
        }
    }
    freeaddrinfo(list);
    return fd;
}

#endif
