/*
 * dhcpc - DHCP client (RFC 2131)
 *
 *   dhcpc [-1b] [-t tries] interface
 *
 * Gets an address for the interface, configures it together with the
 * default route and /etc/resolv.conf, then stays in the background to
 * renew the lease.
 *   -1  exit once the interface is configured
 *   -b  go to the background at once, and never give up (for /etc/rc)
 *   -t  requests to send before giving up (default 5)
 */
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <time.h>
#include "netutil.h"

#define SERVER_PORT     67
#define CLIENT_PORT     68
#define RESOLV_CONF     "/etc/resolv.conf"

enum { DISCOVER = 1, OFFER, REQUEST, DECLINE, ACK, NAK };

struct dhcp {
    uint8_t  op, htype, hlen, hops;
    uint32_t xid;
    uint16_t secs, flags;
    uint32_t ciaddr, yiaddr, siaddr, giaddr;
    uint8_t  chaddr[16];
    uint8_t  sname[64];
    uint8_t  file[128];
    uint32_t magic;
    uint8_t  options[312];
};

#define MAGIC           0x63825363u
#define FIXED_LEN       offsetof(struct dhcp, options)

struct lease {
    in_addr_t addr, mask, bcast, gw, server;
    in_addr_t dns[3];
    int ndns;
    char domain[64];
    uint32_t secs, t1, t2;
};

static const char *ifname;
static uint8_t mac[6];
static int fd, tries = 5, quiet;

static void say(const char *fmt, ...)
{
    va_list ap;

    if (quiet)
        return;
    va_start(ap, fmt);
    printf("dhcpc: %s: ", ifname);
    vprintf(fmt, ap);
    printf("\n");
    fflush(stdout);
    va_end(ap);
}

static time_t uptime(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec;
}

static long uptime_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- messages ---- */

static uint8_t *put_opt(uint8_t *p, int code, const void *data, int len)
{
    *p++ = (uint8_t) code;
    *p++ = (uint8_t) len;
    memcpy(p, data, (size_t) len);
    return p + len;
}

/* Sends a DISCOVER (l == NULL) or a REQUEST: for an offer, or to renew a lease in use
   (renew; to its server if unicast) */
static int send_msg(uint32_t xid, const struct lease *l, int renew, int unicast)
{
    static const uint8_t wanted[] = { 1, 28, 3, 6, 15, 51, 54, 58, 59 };
    uint8_t type = l == NULL ? DISCOVER : REQUEST, *p;
    struct sockaddr_in to;
    struct dhcp m;

    memset(&m, 0, sizeof(m));
    m.op = 1;
    m.htype = 1;
    m.hlen = 6;
    m.xid = xid;
    if (!renew)
        m.flags = htons(0x8000);        /* answer to the broadcast address */
    else
        m.ciaddr = l->addr;
    memcpy(m.chaddr, mac, 6);
    m.magic = htonl(MAGIC);
    p = put_opt(m.options, 53, &type, 1);
    if (l != NULL && !renew) {
        p = put_opt(p, 50, &l->addr, 4);
        p = put_opt(p, 54, &l->server, 4);
    }
    p = put_opt(p, 55, wanted, sizeof(wanted));
    *p++ = 255;
    set_in((struct sockaddr *) &to, unicast ? l->server : htonl(INADDR_BROADCAST));
    to.sin_port = htons(SERVER_PORT);
    /* Some servers want the size of a BOOTP message */
    return sendto(fd, &m, FIXED_LEN + 64 > (size_t) (p - (uint8_t *) &m) ? FIXED_LEN + 64 :
                  (size_t) (p - (uint8_t *) &m), 0, (struct sockaddr *) &to, sizeof(to)) < 0 ? -1 : 0;
}

/* Parses an answer to xid: its type, or 0 if it isn't one */
static int parse_msg(const struct dhcp *m, size_t len, uint32_t xid, struct lease *l)
{
    const uint8_t *p = m->options, *end = (const uint8_t *) m + len;
    int type = 0;

    if (len < FIXED_LEN || m->op != 2 || m->xid != xid || m->magic != htonl(MAGIC) ||
        memcmp(m->chaddr, mac, 6) != 0)
        return 0;
    memset(l, 0, sizeof(*l));
    l->addr = m->yiaddr;
    while (p < end && *p != 255) {
        int code = *p++, n;
        uint32_t v = 0;

        if (code == 0)
            continue;
        if (p >= end || p + 1 + *p > end)
            break;
        n = *p++;
        if (n >= 4)
            memcpy(&v, p, 4);
        switch (code) {
        case 1: l->mask = v; break;
        case 3: l->gw = v; break;
        case 6:
            for (int i = 0; i + 4 <= n && l->ndns < 3; i += 4)
                memcpy(&l->dns[l->ndns++], p + i, 4);
            break;
        case 15:
            snprintf(l->domain, sizeof(l->domain), "%.*s", n < 63 ? n : 63, (const char *) p);
            break;
        case 28: l->bcast = v; break;
        case 51: l->secs = ntohl(v); break;
        case 53: type = n ? *p : 0; break;
        case 54: l->server = v; break;
        case 58: l->t1 = ntohl(v); break;
        case 59: l->t2 = ntohl(v); break;
        }
        p += n;
    }
    return type;
}

/* Waits ms for an answer of type want (or a NAK) */
static int wait_msg(uint32_t xid, int want, long ms, struct lease *l)
{
    long end = uptime_ms() + ms, left;
    struct dhcp m;

    while ((left = end - uptime_ms()) > 0) {
        struct pollfd pfd = { fd, POLLIN, 0 };
        ssize_t n;
        int type;

        if (poll(&pfd, 1, (int) left) <= 0)
            continue;
        n = recv(fd, &m, sizeof(m), 0);
        if (n <= 0)
            continue;
        type = parse_msg(&m, (size_t) n, xid, l);
        if (type == want || type == NAK)
            return type;
    }
    return 0;
}

/* ---- configuration ---- */

/* The domain name comes from the network: only the characters of a host name go into the file */
static int domain_ok(const char *s)
{
    return *s != '\0' && s[strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_")] == '\0';
}

static void write_resolv(const struct lease *l)
{
    char text[256], old[256];
    size_t n = 0;
    ssize_t r = -1;
    int f;

    if (l->ndns == 0)
        return;
    if (domain_ok(l->domain))
        n += (size_t) snprintf(text + n, sizeof(text) - n, "search %s\n", l->domain);
    for (int i = 0; i < l->ndns; i++) {
        struct in_addr a = { l->dns[i] };

        n += (size_t) snprintf(text + n, sizeof(text) - n, "nameserver %s\n", inet_ntoa(a));
    }
    /* It rarely changes: don't write to the disk at every boot */
    f = open(RESOLV_CONF, O_RDONLY);
    if (f >= 0) {
        r = read(f, old, sizeof(old));
        close(f);
    }
    if (r == (ssize_t) n && memcmp(old, text, n) == 0)
        return;
    f = open(RESOLV_CONF, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (f < 0 || write(f, text, n) != (ssize_t) n)
        say("%s: %s", RESOLV_CONF, strerror(errno));
    if (f >= 0)
        close(f);
}

static int configure(const struct lease *l)
{
    struct in_addr a = { l->addr };

    if (if_set_addr(fd, SIOCSIFADDR, ifname, l->addr) < 0 ||
        (l->mask && if_set_addr(fd, SIOCSIFNETMASK, ifname, l->mask) < 0) ||
        (l->bcast && if_set_addr(fd, SIOCSIFBRDADDR, ifname, l->bcast) < 0)) {
        say("configuring %s: %s", inet_ntoa(a), strerror(errno));
        return -1;
    }
    if (l->gw && route_change(fd, SIOCADDRT, 0, 0, l->gw, ifname) < 0 && errno != EEXIST)
        say("default route: %s", strerror(errno));
    write_resolv(l);
    return 0;
}

/* The interface up, without an address */
static int deconfigure(void)
{
    struct ifreq ifr;

    if (if_set_addr(fd, SIOCSIFADDR, ifname, 0) < 0 || if_ioctl(fd, SIOCGIFFLAGS, ifname, &ifr) < 0)
        return -1;
    ifr.ifr_flags |= IFF_UP;
    return if_ioctl(fd, SIOCSIFFLAGS, ifname, &ifr);
}

/* ---- protocol ---- */

/* Discover, offer, request, ack: 0 with the interface configured */
static int get_lease(struct lease *l)
{
    long wait = 1000;

    for (int i = 0; tries == 0 || i < tries; i++) {
        uint32_t xid = (uint32_t) random();
        struct lease offer;

        if (send_msg(xid, NULL, 0, 0) < 0)
            say("sending: %s", strerror(errno));
        if (wait_msg(xid, OFFER, wait, &offer) == OFFER && offer.addr && offer.server &&
            send_msg(xid, &offer, 0, 0) == 0 && wait_msg(xid, ACK, wait, l) == ACK && l->addr) {
            if (l->server == 0)
                l->server = offer.server;
            return configure(l);
        }
        /* A server refusing at once must not be asked again at once */
        sleep(1);
        if (wait < 60000)
            wait *= 2;
    }
    return -1;
}

/* Keeps the lease until it expires or the server takes it back */
static void keep_lease(struct lease *l)
{
    for (;;) {
        time_t start = uptime(), t1, t2, now;
        int renewed = 0;

        if (l->secs == 0xFFFFFFFFu)
            for (;;)
                pause();
        if (l->secs == 0)
            l->secs = 3600;
        t1 = l->t1 && l->t1 < l->secs ? l->t1 : l->secs / 2;
        t2 = l->t2 && l->t2 < l->secs ? l->t2 : l->secs / 8 * 7;
        while ((now = uptime() - start) < t1)
            sleep((unsigned) (t1 - now));
        while (!renewed && (now = uptime() - start) < (time_t) l->secs) {
            uint32_t xid = (uint32_t) random();
            long left = (long) l->secs - now, wait = left / 8 < 60 ? left / 8 + 1 : 60;
            struct lease n;
            int type;

            send_msg(xid, l, 1, now < t2);
            type = wait_msg(xid, ACK, wait * 1000, &n);
            if (type == NAK)
                return;
            if (type == ACK) {
                if (n.server == 0)
                    n.server = l->server;
                if (n.addr != l->addr)
                    deconfigure();
                *l = n;
                configure(l);
                renewed = 1;
            }
        }
        if (!renewed)
            return;
    }
}

static void usage(void)
{
    fprintf(stderr, "Usage: dhcpc [-1b] [-t tries] interface\n");
    exit(2);
}

int main(int argc, char **argv)
{
    int c, once = 0, background = 0, on = 1;
    struct sockaddr_in any;
    struct ifreq ifr;
    struct lease l;
    struct in_addr a;

    while ((c = getopt(argc, argv, "1bt:")) != -1) {
        switch (c) {
        case '1': once = 1; break;
        case 'b': background = 1; break;
        case 't': tries = atoi(optarg); break;
        default: usage();
        }
    }
    if (optind != argc - 1 || tries < 1)
        usage();
    ifname = argv[optind];
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        err(1, "socket");
    if (if_ioctl(fd, SIOCGIFHWADDR, ifname, &ifr) < 0)
        err(1, "%s", ifname);
    if (ifr.ifr_hwaddr.sa_family != ARPHRD_ETHER)
        errx(1, "%s: not an Ethernet interface", ifname);
    memcpy(mac, ifr.ifr_hwaddr.sa_data, 6);
    srandom((unsigned) time(NULL) ^ (unsigned) getpid() ^ (unsigned) mac[5] << 24 ^ (unsigned) uptime_ms());
    set_in((struct sockaddr *) &any, INADDR_ANY);
    any.sin_port = htons(CLIENT_PORT);
    if (setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on)) < 0 ||
        setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, ifname, (socklen_t) strlen(ifname)) < 0 ||
        bind(fd, (struct sockaddr *) &any, sizeof(any)) < 0)
        err(1, "%s", ifname);
    if (background) {
        quiet = 1;
        tries = 0;
        if (daemon(0, 0) < 0)
            err(1, "daemon");
    }
    for (;;) {
        if (deconfigure() < 0)
            err(1, "%s", ifname);
        if (get_lease(&l) < 0) {
            say("no answer from a DHCP server");
            return 1;
        }
        a.s_addr = l.addr;
        say("address %s, lease of %lu seconds", inet_ntoa(a), (unsigned long) l.secs);
        if (once)
            return 0;
        if (!quiet) {
            quiet = 1;
            if (daemon(0, 0) < 0)
                err(1, "daemon");
        }
        keep_lease(&l);
        tries = 0;
    }
}
