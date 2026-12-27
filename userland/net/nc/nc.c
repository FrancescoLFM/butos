/*
 * nc - connect standard input and output to a socket
 *
 *   nc [-nuvU] [-p port] [-w seconds] host port     connect
 *   nc -l [-knuvU] [-w seconds] [address] port      wait for a connection
 *   nc -z [-nv] [-w seconds] host port[-port]       only see which ports are open
 *
 *   -U  Unix domain socket: a path takes the place of host and port
 *   -k  after a connection wait for another one
 *   -w  limit for connecting, and for a connection without traffic
 *
 * At the end of the standard input the sending side of the connection is
 * closed; the program ends when the other side closes too. If the other side is
 * the first, what is left of the standard input is sent before ending, unless
 * it is a terminal: nobody would type the end of file.
 */
#include <poll.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/un.h>
#include "netutil.h"

static int udp, verbose, numeric, secs;

static void usage(void)
{
    fprintf(stderr, "Usage: nc [-nuvU] [-p port] [-w seconds] host port\n"
                    "       nc -l [-knuvU] [-w seconds] [address] port\n"
                    "       nc -z [-nv] [-w seconds] host port[-port]\n");
    exit(2);
}

static int number(const char *s, int max)
{
    char *end;
    long v = strtol(s, &end, 10);

    if (*s == '\0' || *end != '\0' || v < 0 || v > max)
        errx(2, "%s: invalid number", s);
    return (int) v;
}

/* Bytes on their way in one direction */
struct flow {
    char buf[65536];
    size_t off, len;
    int eof;                    /* nothing more to read */
};

/* Reads into an empty flow: 0, or -1 on an error other than having to wait */
static int fill(struct flow *f, int fd)
{
    ssize_t n = read(fd, f->buf, sizeof(f->buf));

    if (n < 0)
        return errno == EAGAIN || errno == EINTR ? 0 : -1;
    f->off = 0;
    f->len = (size_t) n;
    /* An empty datagram isn't the end */
    if (n == 0 && !(udp && fd > 2))
        f->eof = 1;
    return 0;
}

static int drain(struct flow *f, int fd)
{
    ssize_t n = fd > 2 ? send(fd, f->buf + f->off, f->len, MSG_NOSIGNAL) : write(fd, f->buf + f->off, f->len);

    if (n < 0)
        return errno == EAGAIN || errno == EINTR ? 0 : -1;
    f->off += (size_t) n;
    f->len -= (size_t) n;
    return 0;
}

/* Copies between the socket and stdin/stdout until both directions are over: exit status */
static int relay(int fd)
{
    static struct flow in, out;     /* from the socket, to the socket */
    int shut = 0;

    in.len = out.len = 0;
    in.eof = out.eof = 0;
    /* Only the socket: the flags of the terminal belong to the shell too */
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    while (!in.eof || in.len > 0 || !shut) {
        struct pollfd p[3] = {
            { fd, (short) ((in.len == 0 && !in.eof ? POLLIN : 0) | (out.len > 0 ? POLLOUT : 0)), 0 },
            { out.len == 0 && !out.eof ? 0 : -1, POLLIN, 0 },
            { in.len > 0 ? 1 : -1, POLLOUT, 0 },
        };
        int r = poll(p, 3, secs ? secs * 1000 : -1);

        if (r < 0) {
            if (errno == EINTR)
                continue;
            err(1, "poll");
        }
        if (r == 0)
            return udp ? 0 : 1;     /* -w */
        if (in.eof && (p[0].revents & (POLLHUP | POLLERR))) {
            /* The connection is over in both directions */
            out.len = 0;
            out.eof = shut = 1;
        } else if (!in.eof && in.len == 0 && (p[0].revents & (POLLIN | POLLHUP | POLLERR))) {
            if (fill(&in, fd) < 0) {
                warn("receiving");
                return 1;
            }
            if (in.eof && isatty(0))
                out.eof = 1;
        }
        if (out.len > 0 && (p[0].revents & POLLOUT) && drain(&out, fd) < 0) {
            /* The other side doesn't listen anymore, but may have said something before */
            out.len = 0;
            out.eof = shut = 1;
        }
        if (p[1].revents && !out.eof && fill(&out, 0) < 0)
            out.eof = 1;
        if (p[2].revents && drain(&in, 1) < 0)
            err(1, "standard output");
        if (out.eof && out.len == 0 && !shut) {
            shut = 1;
            if (!udp)
                shutdown(fd, SHUT_WR);
        }
    }
    return 0;
}

static void say(const char *what, const struct sockaddr *sa, socklen_t len)
{
    char host[NI_MAXHOST], port[NI_MAXSERV];

    if (verbose && sa->sa_family == AF_INET &&
        getnameinfo(sa, len, host, sizeof(host), port, sizeof(port),
                    (numeric ? NI_NUMERICHOST : 0) | NI_NUMERICSERV) == 0)
        fprintf(stderr, "nc: %s %s port %s\n", what, host, port);
}

static socklen_t unix_addr(struct sockaddr_un *un, const char *path)
{
    memset(un, 0, sizeof(*un));
    un->sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(un->sun_path))
        errx(1, "%s: path too long", path);
    strcpy(un->sun_path, path);
    return sizeof(*un);
}

static int serve(const struct sockaddr *sa, socklen_t len, const char *name, int keep)
{
    int on = 1, fd, status, type = udp ? SOCK_DGRAM : SOCK_STREAM;

    do {
        struct sockaddr_storage peer;
        socklen_t plen = sizeof(peer);
        int l = socket(sa->sa_family, type, 0);

        if (l < 0)
            err(1, "socket");
        setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
        if (bind(l, sa, len) < 0 || (!udp && listen(l, 5) < 0))
            err(1, "%s", name);
        if (verbose)
            fprintf(stderr, "nc: listening on %s\n", name);
        do {
            memset(&peer, 0, sizeof(peer));
            if (udp) {
                /* The first datagram, left there, tells who the other side is */
                char c;

                if (recvfrom(l, &c, 1, MSG_PEEK, (struct sockaddr *) &peer, &plen) < 0 ||
                    connect(l, (struct sockaddr *) &peer, plen) < 0)
                    err(1, "receiving");
                fd = l;
            } else {
                fd = accept(l, (struct sockaddr *) &peer, &plen);
                if (fd < 0)
                    err(1, "accept");
                if (!keep)
                    close(l);
            }
            say("connection from", (struct sockaddr *) &peer, plen);
            status = relay(fd);
            close(fd);
        } while (keep && !udp);
    } while (keep);
    return status;
}

/* Ports from first to last: whether at least one is open */
static int scan(const char *host, char *range)
{
    char *dash = strchr(range, '-'), port[8];
    int first, last, found = 0;
    const char *why;

    if (dash != NULL)
        *dash = '\0';
    first = number(range, 65535);
    last = dash != NULL ? number(dash + 1, 65535) : first;
    for (int i = first; i <= last; i++) {
        int fd;

        snprintf(port, sizeof(port), "%d", i);
        fd = net_connect(host, port, SOCK_STREAM, secs ? secs : 5, &why);
        if (fd >= 0) {
            found = 1;
            printf("%s port %d open\n", host, i);
            close(fd);
        } else if (verbose) {
            printf("%s port %d: %s\n", host, i, why);
        }
    }
    return !found;
}

int main(int argc, char **argv)
{
    int c, listening = 0, keep = 0, zero = 0, local = 0, lport = 0, fd;
    struct sockaddr_storage ss;
    struct sockaddr_in *sin = (struct sockaddr_in *) &ss;
    struct addrinfo hints, *ai;
    const char *why = "";
    socklen_t len;

    while ((c = getopt(argc, argv, "klnp:uvw:zU")) != -1) {
        switch (c) {
        case 'k': keep = 1; break;
        case 'l': listening = 1; break;
        case 'n': numeric = 1; break;
        case 'p': lport = number(optarg, 65535); break;
        case 'u': udp = 1; break;
        case 'v': verbose = 1; break;
        case 'w': secs = number(optarg, 86400); break;
        case 'z': zero = 1; break;
        case 'U': local = 1; break;
        default: usage();
        }
    }
    argc -= optind;
    argv += optind;
    if ((keep && !listening) || (zero && (listening || udp || local)) || (lport && (listening || local)))
        usage();

    if (local) {
        if (argc != 1)
            usage();
        len = unix_addr((struct sockaddr_un *) &ss, argv[0]);
        if (listening)
            return serve((struct sockaddr *) &ss, len, argv[0], keep);
        fd = socket(AF_UNIX, udp ? SOCK_DGRAM : SOCK_STREAM, 0);
        if (fd < 0 || connect(fd, (struct sockaddr *) &ss, len) < 0)
            err(1, "%s", argv[0]);
        return relay(fd);
    }
    if (listening) {
        if (argc != 1 && argc != 2)
            usage();
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_flags = AI_PASSIVE;
        hints.ai_socktype = udp ? SOCK_DGRAM : SOCK_STREAM;
        c = getaddrinfo(argc == 2 ? argv[0] : NULL, argv[argc - 1], &hints, &ai);
        if (c)
            errx(1, "%s: %s", argv[0], gai_strerror(c));
        return serve(ai->ai_addr, ai->ai_addrlen, argv[argc - 1], keep);
    }
    if (argc != 2)
        usage();
    if (numeric && inet_pton(AF_INET, argv[0], &sin->sin_addr) != 1)
        errx(1, "%s: not an IPv4 address", argv[0]);
    if (zero)
        return scan(argv[0], argv[1]);
    if (lport) {
        /* A chosen local port: one address only */
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = udp ? SOCK_DGRAM : SOCK_STREAM;
        c = getaddrinfo(argv[0], argv[1], &hints, &ai);
        if (c)
            errx(1, "%s: %s", argv[0], gai_strerror(c));
        fd = socket(AF_INET, ai->ai_socktype, 0);
        c = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &c, sizeof(c));
        set_in((struct sockaddr *) sin, INADDR_ANY);
        sin->sin_port = htons((uint16_t) lport);
        if (fd < 0 || bind(fd, (struct sockaddr *) sin, sizeof(*sin)) < 0)
            err(1, "port %d", lport);
        set_timeout(fd, secs);
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) < 0)
            errx(1, "%s port %s: %s", argv[0], argv[1], strerror(errno == EINPROGRESS ? ETIMEDOUT : errno));
    } else {
        fd = net_connect(argv[0], argv[1], udp ? SOCK_DGRAM : SOCK_STREAM, secs, &why);
        if (fd < 0)
            errx(1, "%s port %s: %s", argv[0], argv[1], why);
    }
    len = sizeof(ss);
    if (!udp && getpeername(fd, (struct sockaddr *) &ss, &len) == 0)
        say("connected to", (struct sockaddr *) &ss, len);
    return relay(fd);
}
