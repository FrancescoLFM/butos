/*
 * Resolver: /etc/hosts, then the DNS servers of /etc/resolv.conf (RFC 1035)
 * over UDP, or TCP for the answers that don't fit in a datagram.
 *
 * An answer is accepted only if it comes from the server asked (the socket
 * is connected), to the random port and with the random identifier of the
 * question, and repeats the question.
 */

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include "resolv.h"

#define DNS_PORT        53
#define TYPE_A          1
#define TYPE_CNAME      5
#define TYPE_PTR        12
#define CLASS_IN        1
#define HEADER          12
#define QUERY_MAX       (HEADER + __NAME_SIZE + 4)
#define ANSWER_MAX      4096
#define CNAME_MAX       16

#define FLAG_QR         0x8000
#define FLAG_TC         0x0200
#define FLAG_RD         0x0100
#define RCODE_NXDOMAIN  3

struct conf {
    struct in_addr server[3];
    int nservers;
    char search[__NAME_SIZE];   /* domains separated by spaces */
    int ndots, timeout, attempts;
};

/* ---- files ---- */

static int option(const char *word, const char *name, int max, int *value)
{
    size_t n = strlen(name);
    int v;

    if (strncmp(word, name, n) != 0)
        return 0;
    v = atoi(word + n);
    if (v >= 0)
        *value = v < max ? v : max;
    return 1;
}

static void read_conf(struct conf *c)
{
    char line[512], *save, *word, *rest;
    FILE *f;

    memset(c, 0, sizeof *c);
    c->ndots = 1;
    c->timeout = 5;
    c->attempts = 2;
    f = fopen("/etc/resolv.conf", "r");
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "#;\n")] = '\0';
        word = strtok_r(line, " \t", &save);
        if (!word)
            continue;
        if (!strcmp(word, "nameserver")) {
            word = strtok_r(NULL, " \t", &save);
            if (word && c->nservers < 3 && inet_pton(AF_INET, word, &c->server[c->nservers]) == 1)
                c->nservers++;
        } else if (!strcmp(word, "search") || !strcmp(word, "domain")) {
            rest = strtok_r(NULL, "", &save);
            strlcpy(c->search, rest ? rest : "", sizeof c->search);
        } else if (!strcmp(word, "options")) {
            while ((word = strtok_r(NULL, " \t", &save)) != NULL)
                if (!option(word, "ndots:", 15, &c->ndots) && !option(word, "timeout:", 30, &c->timeout))
                    option(word, "attempts:", 5, &c->attempts);
        }
    }
    if (f)
        fclose(f);
    if (!c->nservers)
        c->server[c->nservers++].s_addr = htonl(INADDR_LOOPBACK);
    if (!c->timeout)
        c->timeout = 1;
    if (!c->attempts)
        c->attempts = 1;
}

/* The lines of /etc/hosts about a name (addrs != NULL) or an address: how many addresses,
   or whether the address has a name. canon gets the first name of the first line */
static int search_hosts(const char *name, struct in_addr *addrs, int max, struct in_addr addr, char *canon)
{
    char line[512], *save, *word, *first;
    FILE *f = fopen("/etc/hosts", "r");
    struct in_addr a;
    int n = 0, match;

    if (!f)
        return 0;
    while (n < max && fgets(line, sizeof line, f)) {
        line[strcspn(line, "#\n")] = '\0';
        word = strtok_r(line, " \t", &save);
        if (!word || inet_pton(AF_INET, word, &a) != 1)
            continue;
        first = strtok_r(NULL, " \t", &save);
        if (!first)
            continue;
        if (addrs) {
            match = 0;
            for (word = first; word && !match; word = strtok_r(NULL, " \t", &save))
                match = !strcasecmp(word, name);
        } else
            match = a.s_addr == addr.s_addr;
        if (!match)
            continue;
        if (!n)
            strlcpy(canon, first, __NAME_SIZE);
        if (addrs)
            addrs[n] = a;
        n++;
    }
    fclose(f);
    return n;
}

/* ---- messages ---- */

static unsigned get16(const unsigned char *p)
{
    return (unsigned) p[0] << 8 | p[1];
}

static unsigned char *put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char) (v >> 8);
    p[1] = (unsigned char) v;
    return p + 2;
}

/* Question about name: its length, 0 if name isn't valid */
static size_t make_query(unsigned char *q, const char *name, int type)
{
    unsigned char *p = q;
    size_t total = strlen(name);

    if (total && name[total - 1] == '.')
        total--;
    if (!total || total > 253)
        return 0;
    p = put16(p, arc4random() & 0xFFFF);
    p = put16(p, FLAG_RD);
    p = put16(p, 1);
    memset(p, 0, 6);
    p += 6;
    while (total) {
        const char *dot = memchr(name, '.', total);
        size_t n = dot ? (size_t) (dot - name) : total;

        if (!n || n > 63 || (dot && n + 1 == total))
            return 0;
        *p++ = (unsigned char) n;
        memcpy(p, name, n);
        p += n;
        if (dot)
            n++;
        name += n;
        total -= n;
    }
    *p++ = 0;
    p = put16(p, (unsigned) type);
    p = put16(p, CLASS_IN);
    return (size_t) (p - q);
}

/* Name at offset pos as text (__NAME_SIZE bytes): the offset after it, 0 if it's malformed or
   has characters that don't belong in a host name, which could fool whoever prints or uses it */
static size_t get_name(const unsigned char *m, size_t len, size_t pos, char *out)
{
    size_t next = 0, n = 0;
    int jumps = 0;

    for (;;) {
        unsigned c;

        if (pos >= len)
            return 0;
        c = m[pos++];
        if (c >= 0xC0) {
            if (pos >= len || ++jumps > 32)
                return 0;
            if (!next)
                next = pos + 1;
            pos = (c & 0x3F) << 8 | m[pos];
            continue;
        }
        if (!c)
            break;
        if (c > 63 || pos + c > len || n + c + 1 >= __NAME_SIZE)
            return 0;
        if (n)
            out[n++] = '.';
        while (c--) {
            unsigned char ch = m[pos++];

            if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
                  ch == '-' || ch == '_'))
                return 0;
            out[n++] = (char) ch;
        }
    }
    out[n] = '\0';
    return next ? next : pos;
}

/* Offset after a name, whatever it contains */
static size_t skip_name(const unsigned char *m, size_t len, size_t pos)
{
    while (pos < len) {
        unsigned c = m[pos++];

        if (!c)
            return pos;
        if (c >= 0xC0)
            return pos + 1;
        pos += c;
    }
    return 0;
}

/* Whether m is the answer to the question q */
static int is_answer(const unsigned char *m, size_t len, const unsigned char *q, size_t qlen)
{
    if (len < qlen || get16(m) != get16(q) || !(get16(m + 2) & FLAG_QR) || get16(m + 4) != 1)
        return 0;
    /* Upper and lower case may have changed; the length bytes aren't letters */
    for (size_t i = HEADER; i < qlen; i++) {
        unsigned a = m[i], b = q[i];

        if (a != b && !((a ^ b) == 0x20 && (a | 0x20) >= 'a' && (a | 0x20) <= 'z'))
            return 0;
    }
    return 1;
}

/* ---- transport ---- */

static long now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Waits for events until the time end: 0 or -1 */
static int wait_fd(int fd, int events, long end)
{
    struct pollfd p = { fd, (short) events, 0 };
    long left;

    while ((left = end - now_ms()) > 0) {
        int r = poll(&p, 1, (int) left);

        if (r > 0)
            return 0;
        if (r < 0 && errno != EINTR)
            return -1;
    }
    return -1;
}

static int open_server(int type, struct in_addr server, long end)
{
    struct sockaddr_in to;
    int fd = socket(AF_INET, type | SOCK_CLOEXEC | SOCK_NONBLOCK, 0), err = 0;
    socklen_t len = sizeof err;

    if (fd < 0)
        return -1;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(DNS_PORT);
    to.sin_addr = server;
    if (!connect(fd, (struct sockaddr *) &to, sizeof to))
        return fd;
    if (errno == EINPROGRESS && !wait_fd(fd, POLLOUT, end) &&
        !getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) && !err)
        return fd;
    close(fd);
    return -1;
}

static size_t ask_udp(struct in_addr server, int timeout, const unsigned char *q, size_t qlen, unsigned char *m)
{
    long end = now_ms() + timeout * 1000;
    int fd = open_server(SOCK_DGRAM, server, end);
    ssize_t n = 0;

    if (fd < 0)
        return 0;
    if (send(fd, q, qlen, MSG_NOSIGNAL) == (ssize_t) qlen)
        while (!wait_fd(fd, POLLIN, end)) {
            n = recv(fd, m, ANSWER_MAX, 0);
            if (n > 0 && is_answer(m, (size_t) n, q, qlen))
                break;
            /* Refused: nobody is there. Anything else isn't for us */
            if (n < 0 && errno != EAGAIN && errno != EINTR)
                break;
            n = 0;
        }
    close(fd);
    return n > 0 ? (size_t) n : 0;
}

static int read_all(int fd, unsigned char *p, size_t n, long end)
{
    while (n) {
        ssize_t r;

        if (wait_fd(fd, POLLIN, end))
            return -1;
        r = recv(fd, p, n, 0);
        if (r < 0 && (errno == EAGAIN || errno == EINTR))
            continue;
        if (r <= 0)
            return -1;
        p += r;
        n -= (size_t) r;
    }
    return 0;
}

static size_t ask_tcp(struct in_addr server, int timeout, const unsigned char *q, size_t qlen, unsigned char *m)
{
    long end = now_ms() + timeout * 1000;
    int fd = open_server(SOCK_STREAM, server, end);
    unsigned char out[2 + QUERY_MAX], size[2];
    size_t n = 0;

    if (fd < 0)
        return 0;
    put16(out, (unsigned) qlen);
    memcpy(out + 2, q, qlen);
    if (send(fd, out, qlen + 2, MSG_NOSIGNAL) == (ssize_t) qlen + 2 && !read_all(fd, size, 2, end)) {
        n = get16(size);
        if (n > ANSWER_MAX)
            n = ANSWER_MAX;     /* the rest are more addresses than anybody needs */
        if (read_all(fd, m, n, end) || !is_answer(m, n, q, qlen))
            n = 0;
    }
    close(fd);
    return n;
}

/* Asks the servers in turn: the length of the answer in m, or an EAI_* error */
static int ask(const struct conf *c, const char *name, int type, unsigned char *m)
{
    unsigned char q[QUERY_MAX];
    size_t qlen = make_query(q, name, type), n, full;
    int err = EAI_AGAIN;

    if (!qlen)
        return EAI_NONAME;
    for (int i = 0; i < c->attempts * c->nservers; i++) {
        struct in_addr server = c->server[i % c->nservers];
        unsigned rcode;

        n = ask_udp(server, c->timeout, q, qlen, m);
        if (n && (get16(m + 2) & FLAG_TC)) {
            full = ask_tcp(server, c->timeout, q, qlen, m);
            if (!full)
                continue;
            n = full;
        }
        if (!n)
            continue;
        rcode = get16(m + 2) & 15;
        if (rcode == RCODE_NXDOMAIN)
            return EAI_NONAME;
        if (!rcode)
            return (int) n;
        err = rcode == 2 ? EAI_AGAIN : EAI_FAIL;
    }
    return err;
}

/* ---- answers ---- */

/* Looks for the records of type about name, following its aliases: the addresses go in addrs
   (TYPE_A) or the target of the first one in canon (TYPE_PTR). Returns how many, 0 if none */
static int parse(const unsigned char *m, size_t len, const char *name, int type, struct in_addr *addrs, int max,
                 char *canon)
{
    size_t start = skip_name(m, len, HEADER);
    unsigned count = get16(m + 6);
    char owner[__NAME_SIZE], target[__NAME_SIZE];
    int n = 0;

    if (!start)
        return 0;
    start += 4;
    strlcpy(canon, name, __NAME_SIZE);
    if (*canon && canon[strlen(canon) - 1] == '.')
        canon[strlen(canon) - 1] = '\0';
    for (int alias = 0; alias < CNAME_MAX; alias++) {
        size_t pos = start;
        int found = 0;

        for (unsigned i = 0; i < count; i++) {
            size_t data = skip_name(m, len, pos), size;
            int mine, t;

            if (!data || data + 10 > len)
                break;
            mine = get_name(m, len, pos, owner) && !strcasecmp(owner, canon) && get16(m + data + 2) == CLASS_IN;
            t = (int) get16(m + data);
            size = get16(m + data + 8);
            data += 10;
            if (data + size > len)
                break;
            pos = data + size;
            if (!mine)
                continue;
            if (t == type && type == TYPE_A) {
                if (size == 4 && n < max)
                    memcpy(&addrs[n++], m + data, 4);
            } else if (t == type && get_name(m, len, data, target)) {
                strlcpy(canon, target, __NAME_SIZE);
                return 1;
            } else if (t == TYPE_CNAME && !found) {
                found = get_name(m, len, data, target) != 0;
            }
        }
        if (n || !found)
            break;
        strlcpy(canon, target, __NAME_SIZE);
    }
    return n;
}

static int dns_addrs(const struct conf *c, const char *name, struct in_addr *addrs, int max, char *canon)
{
    unsigned char *m = malloc(ANSWER_MAX);
    int n;

    if (!m)
        return EAI_MEMORY;
    n = ask(c, name, TYPE_A, m);
    if (n > 0) {
        n = parse(m, (size_t) n, name, TYPE_A, addrs, max, canon);
        if (!n)
            n = EAI_NODATA;
    }
    free(m);
    return n;
}

int __name_to_addrs(const char *name, struct in_addr *addrs, int max, char *canon)
{
    struct in_addr none = { 0 };
    char full[2 * __NAME_SIZE], *save, *domain;
    size_t len = strlen(name);
    int n, err = 0, dots = 0;
    struct conf c;

    if (!len || len > 254)
        return EAI_NONAME;
    n = search_hosts(name, addrs, max, none, canon);
    if (n)
        return n;
    /* Never asked to anybody (RFC 6761) */
    if (!strcasecmp(name, "localhost") || (len > 10 && !strcasecmp(name + len - 10, ".localhost"))) {
        addrs[0].s_addr = htonl(INADDR_LOOPBACK);
        strlcpy(canon, name, __NAME_SIZE);
        return 1;
    }

    read_conf(&c);
    for (const char *p = name; *p; p++)
        dots += *p == '.';
    if (dots >= c.ndots) {
        n = dns_addrs(&c, name, addrs, max, canon);
        if (n > 0 || n == EAI_AGAIN || n == EAI_MEMORY)
            return n;
        err = n;
    }
    /* A final dot: the name is complete */
    if (name[len - 1] != '.') {
        for (domain = strtok_r(c.search, " \t", &save); domain; domain = strtok_r(NULL, " \t", &save)) {
            snprintf(full, sizeof full, "%s.%s", name, domain);
            n = dns_addrs(&c, full, addrs, max, canon);
            if (n > 0 || n == EAI_AGAIN || n == EAI_MEMORY)
                return n;
            if (n == EAI_NODATA || !err)
                err = n;
        }
        if (dots < c.ndots) {
            n = dns_addrs(&c, name, addrs, max, canon);
            if (n > 0 || !err || n != EAI_NONAME)
                return n;
        }
    }
    return err ? err : EAI_NONAME;
}

int __addr_to_name(struct in_addr addr, char *name)
{
    const unsigned char *a = (const unsigned char *) &addr;
    char query[40];
    unsigned char *m;
    struct conf c;
    int n;

    if (search_hosts(NULL, NULL, 1, addr, name))
        return 0;
    m = malloc(ANSWER_MAX);
    if (!m)
        return EAI_MEMORY;
    read_conf(&c);
    snprintf(query, sizeof query, "%d.%d.%d.%d.in-addr.arpa", a[3], a[2], a[1], a[0]);
    n = ask(&c, query, TYPE_PTR, m);
    if (n > 0)
        n = parse(m, (size_t) n, query, TYPE_PTR, NULL, 0, name) ? 0 : EAI_NONAME;
    free(m);
    return n;
}

/* ---- <resolv.h> ---- */

int res_init(void)
{
    /* The configuration is read again at each question */
    return 0;
}

int res_query(const char *name, int class, int type, unsigned char *answer, int size)
{
    unsigned char *m = malloc(ANSWER_MAX);
    struct conf c;
    int n;

    if (!m || class != CLASS_IN || size < 0) {
        free(m);
        h_errno = NO_RECOVERY;
        return -1;
    }
    read_conf(&c);
    n = ask(&c, name, type, m);
    if (n > 0) {
        memcpy(answer, m, (size_t) (n < size ? n : size));
        if (get16(m + 6) == 0) {
            h_errno = NO_DATA;
            n = -1;
        }
    } else {
        h_errno = n == EAI_NONAME ? HOST_NOT_FOUND : n == EAI_AGAIN ? TRY_AGAIN : NO_RECOVERY;
        n = -1;
    }
    free(m);
    return n;
}

int res_search(const char *name, int class, int type, unsigned char *answer, int size)
{
    return res_query(name, class, type, answer, size);
}

int dn_expand(const unsigned char *msg, const unsigned char *end, const unsigned char *src, char *dst, int size)
{
    char name[__NAME_SIZE];
    size_t len = (size_t) (end - msg), next;

    if (src < msg || src >= end || !get_name(msg, len, (size_t) (src - msg), name) || (int) strlen(name) >= size)
        return -1;
    strcpy(dst, name);
    next = skip_name(msg, len, (size_t) (src - msg));
    return next ? (int) (next - (size_t) (src - msg)) : -1;
}

int dn_skipname(const unsigned char *src, const unsigned char *end)
{
    size_t next = skip_name(src, (size_t) (end - src), 0);

    return next ? (int) next : -1;
}
