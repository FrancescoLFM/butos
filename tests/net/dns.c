/* Resolver of the libc, against a DNS server that this test runs on the loopback */

#include "tcp.h"
#include <netdb.h>

#define CONF "/etc/resolv.conf"

static char saved[512];
static ssize_t saved_len = -1;
static pid_t server_pid, test_pid;

/* ---- server ---- */

static unsigned char *put(unsigned char *p, unsigned v)
{
    *p++ = (unsigned char) (v >> 8);
    *p++ = (unsigned char) v;
    return p;
}

static unsigned char *put_name(unsigned char *p, const char *name)
{
    while (*name != '\0') {
        size_t n = strcspn(name, ".");

        *p++ = (unsigned char) n;
        memcpy(p, name, n);
        p += n;
        name += n + (name[n] == '.');
    }
    *p++ = 0;
    return p;
}

/* Header of a record whose owner is at an offset of the message, or a name */
static unsigned char *put_record(unsigned char *p, int offset, const char *owner, int type, int len)
{
    p = owner != NULL ? put_name(p, owner) : put(p, 0xC000u | (unsigned) offset);
    p = put(p, (unsigned) type);
    p = put(p, 1);
    p = put(put(p, 0), 60);
    return put(p, (unsigned) len);
}

static unsigned char *put_a(unsigned char *p, int offset, const char *owner, uint32_t addr)
{
    p = put_record(p, offset, owner, 1, 4);
    return put(put(p, addr >> 16), addr & 0xFFFF);
}

/* Answer to the question in m (n bytes): its length, 0 for no answer */
static int answer(unsigned char *m, int n, int tcp)
{
    static int retry;
    unsigned char *p = m + n;
    char name[256] = "";
    int count = 0, rcode = 0, flags = 0x8180;

    for (int i = 12; m[i] != 0; i += m[i] + 1) {
        if (name[0] != '\0')
            strcat(name, ".");
        strncat(name, (char *) m + i + 1, m[i]);
    }
    if (!strcmp(name, "one.test")) {
        p = put_a(p, 12, NULL, 0x01020304);
        count = 1;
    } else if (!strcmp(name, "many.test")) {
        for (; count < 3; count++)
            p = put_a(p, 12, NULL, 0x0A000001u + (unsigned) count);
    } else if (!strcmp(name, "alias.test")) {
        /* The address before the alias, and somebody else's address */
        p = put_a(p, 0, "Real.Test", 0x05060708);
        p = put_a(p, 0, "other.test", 0x06060606);
        p = put_record(p, 12, NULL, 5, 11);
        p = put_name(p, "real.test");
        count = 3;
    } else if (!strcmp(name, "loop.test")) {
        p = put_record(p, 12, NULL, 5, 2);
        p = put(p, 0xC00C);
        count = 1;
    } else if (!strcmp(name, "bad.test")) {
        /* A name that points to itself, and a length beyond the end */
        int here = (int) (p - m);

        p = put_record(p, here, NULL, 5, 2);
        p = put(p, 0xC000u | (unsigned) here);
        p = put_record(p, 12, NULL, 1, 4000);
        count = 2;
    } else if (!strcmp(name, "big.test")) {
        if (!tcp)
            flags |= 0x0200;
        for (; tcp && count < 100; count++)
            p = put_a(p, 12, NULL, 0x0B000001u + (unsigned) count);
    } else if (!strcmp(name, "empty.test")) {
        ;
    } else if (!strcmp(name, "short.search.test")) {
        p = put_a(p, 12, NULL, 0x07070707);
        count = 1;
    } else if (!strcmp(name, "retry.test")) {
        if (retry++ == 0)
            return 0;
        p = put_a(p, 12, NULL, 0x09090909);
        count = 1;
    } else if (!strcmp(name, "dead.test")) {
        return 0;
    } else if (!strcmp(name, "broken.test")) {
        rcode = 2;
    } else if (!strcmp(name, "4.3.2.1.in-addr.arpa")) {
        p = put_record(p, 12, NULL, 12, 10);
        p = put_name(p, "one.test");
        count = 1;
    } else if (!strcmp(name, "5.3.2.1.in-addr.arpa")) {
        p = put_record(p, 12, NULL, 12, 8);
        p = put_name(p, "\033[31m;");       /* not a host name */
        count = 1;
    } else {
        rcode = 3;
    }
    put(m + 2, (unsigned) (flags | rcode));
    put(m + 6, (unsigned) count);
    return (int) (p - m);
}

static int server(void *arg)
{
    static unsigned char m[4096], fake[4096];
    int *fd = arg;

    for (;;) {
        struct pollfd p[2] = { { fd[0], POLLIN, 0 }, { fd[1], POLLIN, 0 } };
        struct sockaddr_in from;
        socklen_t len = sizeof(from);
        int n, c;

        CHECK(poll(p, 2, -1) > 0);
        if (p[0].revents) {
            n = (int) recvfrom(fd[0], m, 512, 0, SA(&from), &len);
            CHECK(n > 12);
            /* Forged answers: another identifier, another question */
            memcpy(fake, m, (size_t) n);
            fake[0] ^= 1;
            put(fake + 2, 0x8183);
            sendto(fd[0], fake, (size_t) n, 0, SA(&from), len);
            fake[0] ^= 1;
            fake[13] ^= 1;
            sendto(fd[0], fake, (size_t) n, 0, SA(&from), len);
            n = answer(m, n, 0);
            if (n > 0)
                sendto(fd[0], m, (size_t) n, 0, SA(&from), len);
        }
        if (p[1].revents) {
            c = accept(fd[1], NULL, NULL);
            CHECK(c >= 0);
            CHECK_EQ(read_all(c, m, 2), 2);
            n = m[0] << 8 | m[1];
            CHECK_EQ(read_all(c, m + 2, (size_t) n), n);
            n = answer(m + 2, n, 1);
            put(m, (unsigned) n);
            /* In pieces */
            write_all(c, m, 1);
            usleep(20000);
            write_all(c, m + 1, 100);
            usleep(20000);
            write_all(c, m + 101, (size_t) n + 2 - 101);
            close(c);
        }
    }
    return 0;
}

/* ---- test ---- */

static void write_conf(const char *text, size_t n)
{
    int fd = open(CONF, O_WRONLY | O_CREAT | O_TRUNC, 0644);

    CHECK(fd >= 0);
    write_all(fd, text, n);
    close(fd);
}

static void restore(void)
{
    if (getpid() != test_pid)
        return;
    if (server_pid > 0)
        kill(server_pid, SIGKILL);
    if (saved_len >= 0)
        write_conf(saved, (size_t) saved_len);
    else
        unlink(CONF);
}

/* Addresses of name: how many, or the error; the first one in *first */
static int look(const char *name, uint32_t *first, char *canon)
{
    struct addrinfo hints, *ai;
    int e, n = 0;

    memset(&hints, 0, sizeof(hints));
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_CANONNAME;
    e = getaddrinfo(name, "80", &hints, &ai);
    if (e)
        return e;
    *first = ntohl(((struct sockaddr_in *) ai->ai_addr)->sin_addr.s_addr);
    CHECK_EQ(ntohs(((struct sockaddr_in *) ai->ai_addr)->sin_port), 80);
    if (canon != NULL)
        strcpy(canon, ai->ai_canonname);
    for (struct addrinfo *i = ai; i != NULL; i = i->ai_next)
        n++;
    freeaddrinfo(ai);
    return n;
}

static void test_dns(void)
{
    static const char conf[] = "# test\nnameserver 127.0.0.1\nsearch nowhere.test search.test\n"
                               "options timeout:1 attempts:2\n";
    struct sockaddr_in a = in(INADDR_LOOPBACK, 53);
    struct hostent *h;
    struct in_addr ip;
    int fd[2] = { socket(AF_INET, SOCK_DGRAM, 0), socket(AF_INET, SOCK_STREAM, 0) }, on = 1;
    char canon[256], host[256], serv[32];
    uint32_t addr = 0;
    long t;

    CHECK_EQ(setsockopt(fd[1], SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on)), 0);
    CHECK_EQ(bind(fd[0], SA(&a), sizeof(a)), 0);
    CHECK_EQ(bind(fd[1], SA(&a), sizeof(a)), 0);
    CHECK_EQ(listen(fd[1], 5), 0);
    server_pid = spawn(server, fd);
    close(fd[0]);
    close(fd[1]);
    write_conf(conf, sizeof(conf) - 1);

    CHECK_EQ(look("one.test", &addr, canon), 1);
    CHECK_EQ(addr, 0x01020304);
    CHECK_EQ(strcmp(canon, "one.test"), 0);
    CHECK_EQ(look("one.test.", &addr, NULL), 1);
    CHECK_EQ(look("many.test", &addr, NULL), 3);
    CHECK_EQ(look("alias.test", &addr, canon), 1);
    CHECK_EQ(addr, 0x05060708);
    CHECK_EQ(strcmp(canon, "real.test"), 0);
    CHECK_EQ(look("loop.test", &addr, NULL), EAI_NODATA);
    CHECK_EQ(look("bad.test", &addr, NULL), EAI_NODATA);
    CHECK_EQ(look("big.test", &addr, NULL), 16);
    CHECK_EQ(addr, 0x0B000001);
    CHECK_EQ(look("empty.test", &addr, NULL), EAI_NODATA);
    CHECK_EQ(look("missing.test", &addr, NULL), EAI_NONAME);
    CHECK_EQ(look("broken.test", &addr, NULL), EAI_AGAIN);
    CHECK_EQ(look("short", &addr, canon), 1);
    CHECK_EQ(strcmp(canon, "short.search.test"), 0);
    CHECK_EQ(look("short.", &addr, NULL), EAI_NONAME);
    CHECK_EQ(look("a..test", &addr, NULL), EAI_NONAME);
    t = now_ms();
    CHECK_EQ(look("retry.test", &addr, NULL), 1);
    CHECK(now_ms() - t >= 900);
    CHECK_EQ(look("dead.test", &addr, NULL), EAI_AGAIN);

    h = gethostbyname("many.test");
    CHECK(h != NULL && h->h_length == 4 && h->h_addr_list[2] != NULL && h->h_addr_list[3] == NULL);
    CHECK(gethostbyname("missing.test") == NULL && h_errno == HOST_NOT_FOUND);
    ip.s_addr = htonl(0x01020304);
    h = gethostbyaddr(&ip, sizeof(ip), AF_INET);
    CHECK(h != NULL);
    CHECK_EQ(strcmp(h->h_name, "one.test"), 0);
    a = in(0x01020305, 22);
    CHECK_EQ(getnameinfo(SA(&a), sizeof(a), host, sizeof(host), serv, sizeof(serv), 0), 0);
    CHECK_EQ(strcmp(host, "1.2.3.5"), 0);
    CHECK_EQ(strcmp(serv, "ssh"), 0);
    CHECK(getnameinfo(SA(&a), sizeof(a), host, sizeof(host), NULL, 0, NI_NAMEREQD) != 0);

    /* No server at all: a quick failure */
    kill(server_pid, SIGKILL);
    waitpid(server_pid, NULL, 0);
    server_pid = 0;
    t = now_ms();
    CHECK_EQ(look("one.test", &addr, NULL), EAI_AGAIN);
    CHECK(now_ms() - t < 500);
}

static void test_local(void)
{
    struct addrinfo hints, *ai;
    struct servent *s;
    uint32_t addr = 0;

    CHECK_EQ(look("localhost", &addr, NULL), 1);
    CHECK_EQ(addr, INADDR_LOOPBACK);
    CHECK_EQ(look("some.localhost", &addr, NULL), 1);
    CHECK_EQ(look("10.1.2.3", &addr, NULL), 1);
    CHECK_EQ(addr, 0x0A010203);
    CHECK_EQ(look("", &addr, NULL), EAI_NONAME);

    memset(&hints, 0, sizeof(hints));
    CHECK_EQ(getaddrinfo(NULL, NULL, NULL, &ai), EAI_NONAME);
    CHECK_EQ(getaddrinfo(NULL, "nonsense", NULL, &ai), EAI_SERVICE);
    CHECK_EQ(getaddrinfo(NULL, "99999", NULL, &ai), EAI_SERVICE);
    hints.ai_flags = AI_NUMERICHOST;
    CHECK_EQ(getaddrinfo("localhost", NULL, &hints, &ai), EAI_NONAME);
    hints.ai_flags = 0;
    hints.ai_family = AF_UNIX;
    CHECK_EQ(getaddrinfo("localhost", NULL, &hints, &ai), EAI_FAMILY);
    hints.ai_family = AF_INET;
    hints.ai_flags = AI_PASSIVE;
    hints.ai_socktype = SOCK_STREAM;
    CHECK_EQ(getaddrinfo(NULL, "http", &hints, &ai), 0);
    CHECK_EQ(((struct sockaddr_in *) ai->ai_addr)->sin_addr.s_addr, INADDR_ANY);
    CHECK_EQ(ntohs(((struct sockaddr_in *) ai->ai_addr)->sin_port), 80);
    CHECK(ai->ai_next == NULL && ai->ai_protocol == IPPROTO_TCP);
    freeaddrinfo(ai);
    /* No type: one entry each */
    CHECK_EQ(getaddrinfo("127.0.0.1", "domain", NULL, &ai), 0);
    CHECK(ai->ai_next != NULL && ai->ai_next->ai_socktype == SOCK_DGRAM);
    freeaddrinfo(ai);

    s = getservbyname("www", "tcp");
    CHECK(s != NULL && ntohs((uint16_t) s->s_port) == 80 && !strcmp(s->s_name, "http"));
    CHECK(getservbyname("http", "udp") == NULL);
    s = getservbyport(htons(53), "udp");
    CHECK(s != NULL && !strcmp(s->s_name, "domain"));
    CHECK_EQ(getprotobyname("icmp")->p_proto, IPPROTO_ICMP);
}

int main(void)
{
    int fd = open(CONF, O_RDONLY);

    test_pid = getpid();
    if (fd >= 0) {
        saved_len = read(fd, saved, sizeof(saved));
        close(fd);
    }
    atexit(restore);
    test_local();
    test_dns();
    return 0;
}
