#include "rt.h"

extern void rt_restorer(void);

const char *test_name = "test";
char **environ;

void *memset(void *s, int c, size_t n)
{
    unsigned char *p = s;

    while (n--)
        *p++ = (unsigned char) c;
    return s;
}

void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *dp = d;
    const unsigned char *sp = s;

    while (n--)
        *dp++ = *sp++;
    return d;
}

void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *dp = d;
    const unsigned char *sp = s;

    if (dp < sp)
        return memcpy(d, s, n);
    while (n--)
        dp[n] = sp[n];
    return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;

    for (size_t i = 0; i < n; i++)
        if (x[i] != y[i])
            return x[i] - y[i];
    return 0;
}

size_t strlen(const char *s)
{
    size_t n = 0;

    while (s[n])
        n++;
    return n;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return (unsigned char) *a - (unsigned char) *b;
}

int strncmp(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i] || !a[i])
            return (unsigned char) a[i] - (unsigned char) b[i];
    }
    return 0;
}

char *strcpy(char *d, const char *s)
{
    char *r = d;

    while ((*d++ = *s++))
        ;
    return r;
}

char *strstr(const char *h, const char *n)
{
    size_t len = strlen(n);

    for (; *h; h++)
        if (!strncmp(h, n, len))
            return (char *) h;
    return len ? NULL : (char *) h;
}

struct out {
    char *buf;
    size_t size, len;
};

static void put(struct out *o, char c)
{
    if (o->len + 1 < o->size)
        o->buf[o->len] = c;
    o->len++;
}

int rt_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    struct out o = { buf, size, 0 };

    for (; *fmt; fmt++) {
        char tmp[24];
        const char *s;
        unsigned long u;
        int base = 10, neg = 0, n = 0;

        if (*fmt != '%') {
            put(&o, *fmt);
            continue;
        }
        fmt++;
        while (*fmt == 'l')
            fmt++;
        switch (*fmt) {
        case 's':
            for (s = va_arg(ap, const char *); s && *s; s++)
                put(&o, *s);
            continue;
        case 'c':
            put(&o, (char) va_arg(ap, int));
            continue;
        case 'd':
        case 'i': {
            long v = va_arg(ap, long);
            neg = v < 0;
            u = neg ? (unsigned long) -v : (unsigned long) v;
            break;
        }
        case 'x':
        case 'p':
            base = 16;
            u = va_arg(ap, unsigned long);
            break;
        case 'u':
            u = va_arg(ap, unsigned long);
            break;
        case '%':
            put(&o, '%');
            continue;
        default:
            put(&o, '%');
            put(&o, *fmt);
            continue;
        }
        do {
            tmp[n++] = "0123456789abcdef"[u % (unsigned long) base];
            u /= (unsigned long) base;
        } while (u);
        if (neg)
            put(&o, '-');
        while (n)
            put(&o, tmp[--n]);
    }
    if (size)
        buf[o.len < size ? o.len : size - 1] = '\0';

    return (int) o.len;
}

int rt_snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = rt_vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

void rt_fprintf(int fd, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = rt_vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > (int) sizeof(buf) - 1)
        n = sizeof(buf) - 1;
    write_full(fd, buf, (size_t) n);
}

void rt_exit(int code)
{
    for (;;)
        sc1(exit, code);
}

void fail(const char *fmt, ...)
{
    char buf[400];
    va_list ap;

    va_start(ap, fmt);
    rt_vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    rt_fprintf(2, "%s: %s\n", test_name, buf);
    rt_exit(1);
}

long sig_handle(int sig, void (*handler)(int), unsigned long flags)
{
    struct butos_sigaction sa;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handler;
    sa.sa_flags = flags | SA_RESTORER;
    sa.sa_restorer = rt_restorer;
    return sc3(sigaction, sig, &sa, 0);
}

long sig_default(int sig)
{
    struct butos_sigaction sa;

    memset(&sa, 0, sizeof(sa));
    return sc3(sigaction, sig, &sa, 0);
}

long now_ms(void)
{
    struct timespec ts;

    sc2(clock_gettime, CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void sleep_ms(long ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000 };

    while (sc2(nanosleep, &ts, &ts) == -EINTR)
        ;
}

pid_t spawn(int (*fn)(void *), void *arg)
{
    long pid = sc0(fork);

    if (pid < 0)
        fail("fork: %ld", pid);
    if (pid == 0)
        rt_exit(fn(arg));
    return (pid_t) pid;
}

int wait_for(pid_t pid)
{
    int status = 0;
    long r;

    while ((r = sc3(waitpid, pid, &status, 0)) == -EINTR)
        ;
    if (r != pid)
        fail("waitpid(%d): %ld", pid, r);
    return status;
}

long read_full(int fd, void *buf, size_t n)
{
    size_t done = 0;

    while (done < n) {
        long r = sc3(read, fd, (char *) buf + done, n - done);
        if (r == -EINTR)
            continue;
        if (r <= 0)
            return done ? (long) done : r;
        done += (size_t) r;
    }
    return (long) done;
}

long write_full(int fd, const void *buf, size_t n)
{
    size_t done = 0;

    while (done < n) {
        long r = sc3(write, fd, (const char *) buf + done, n - done);
        if (r == -EINTR)
            continue;
        if (r <= 0)
            return done ? (long) done : r;
        done += (size_t) r;
    }
    return (long) done;
}

long read_file(const char *path, char *buf, size_t size)
{
    long fd = sc3(open, path, O_RDONLY, 0), n;

    if (fd < 0)
        return fd;
    n = read_full((int) fd, buf, size - 1);
    sc1(close, fd);
    if (n >= 0)
        buf[n] = '\0';
    return n;
}

long write_file(const char *path, const char *data, size_t n)
{
    long fd = sc3(open, path, O_WRONLY | O_CREAT | O_TRUNC, 0644), r;

    if (fd < 0)
        return fd;
    r = write_full((int) fd, data, n);
    sc1(close, fd);
    return r;
}

int rt_start(int argc, char **argv, char **envp)
{
    const char *p;

    environ = envp;
    if (argc > 0) {
        test_name = argv[0];
        for (p = argv[0]; *p; p++)
            if (*p == '/')
                test_name = p + 1;
    }
    return main(argc, argv, envp);
}
