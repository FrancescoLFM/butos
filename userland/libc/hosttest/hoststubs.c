/*
 * Host side of the host tests, compiled with the host headers: the system
 * calls the renamed libc needs (b_read, b_open, ...) mapped onto the host,
 * translating the Linux flag values of the butos ABI, plus the host libc
 * functions used as an oracle (host_*).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>

static int b_errno;

int *b___errno_location(void);
int *b___errno_location(void)
{
    return &b_errno;
}

char **b_environ;
char *b___progname = "hosttest";

static long fail(void)
{
    /* errno values below 35 are the same on Linux, macOS and butos */
    b_errno = errno < 35 ? errno : 5;
    return -1;
}

#define LX_O_CREAT     0100
#define LX_O_EXCL      0200
#define LX_O_NOCTTY    0400
#define LX_O_TRUNC     01000
#define LX_O_APPEND    02000
#define LX_O_NONBLOCK  04000
#define LX_O_DIRECTORY 0200000
#define LX_O_CLOEXEC   02000000

static int to_host_oflags(int f)
{
    int h = f & 3;
    if (f & LX_O_CREAT) h |= O_CREAT;
    if (f & LX_O_EXCL) h |= O_EXCL;
    if (f & LX_O_NOCTTY) h |= O_NOCTTY;
    if (f & LX_O_TRUNC) h |= O_TRUNC;
    if (f & LX_O_APPEND) h |= O_APPEND;
    if (f & LX_O_NONBLOCK) h |= O_NONBLOCK;
    if (f & LX_O_DIRECTORY) h |= O_DIRECTORY;
    if (f & LX_O_CLOEXEC) h |= O_CLOEXEC;
    return h;
}

static int from_host_oflags(int h)
{
    int f = h & 3;
    if (h & O_APPEND) f |= LX_O_APPEND;
    if (h & O_NONBLOCK) f |= LX_O_NONBLOCK;
    return f;
}

long b_read(int fd, void *buf, size_t n)
{
    ssize_t r = read(fd, buf, n);
    return r < 0 ? fail() : r;
}

long b_write(int fd, const void *buf, size_t n)
{
    ssize_t r = write(fd, buf, n);
    return r < 0 ? fail() : r;
}

long b_lseek(int fd, long off, int whence)
{
    off_t r = lseek(fd, off, whence);
    return r < 0 ? fail() : (long) r;
}

int b_open(const char *path, int flags, ...)
{
    va_list ap;
    unsigned int mode;
    int r;

    va_start(ap, flags);
    mode = va_arg(ap, unsigned int);
    va_end(ap);
    r = open(path, to_host_oflags(flags), mode);
    return r < 0 ? (int) fail() : r;
}

int b_close(int fd)
{
    return close(fd) < 0 ? (int) fail() : 0;
}

int b_dup2(int a, int b)
{
    int r = dup2(a, b);
    return r < 0 ? (int) fail() : r;
}

int b_pipe(int p[2])
{
    return pipe(p) < 0 ? (int) fail() : 0;
}

int b_fcntl(int fd, int cmd, ...)
{
    va_list ap;
    long arg;
    int r;

    va_start(ap, cmd);
    arg = va_arg(ap, long);
    va_end(ap);
    switch (cmd) {
    case 0: r = fcntl(fd, F_DUPFD, (int) arg); break;
    case 1030: r = fcntl(fd, F_DUPFD_CLOEXEC, (int) arg); break;
    case 1: r = fcntl(fd, F_GETFD); break;
    case 2: r = fcntl(fd, F_SETFD, (int) arg); break;
    case 3:
        r = fcntl(fd, F_GETFL);
        return r < 0 ? (int) fail() : from_host_oflags(r);
    case 4: r = fcntl(fd, F_SETFL, to_host_oflags((int) arg)); break;
    default:
        b_errno = 22;
        return -1;
    }
    return r < 0 ? (int) fail() : r;
}

int b_isatty(int fd)
{
    return isatty(fd);
}

int b_unlink(const char *p)
{
    return unlink(p) < 0 ? (int) fail() : 0;
}

int b_rmdir(const char *p)
{
    return rmdir(p) < 0 ? (int) fail() : 0;
}

int b_stat(const char *p, void *st)
{
    (void) p;
    (void) st;
    b_errno = 38;
    return -1;
}

int b_fork(void)
{
    pid_t r = fork();
    return r < 0 ? (int) fail() : r;
}

int b_waitpid(int pid, int *st, int opt)
{
    pid_t r = waitpid(pid, st, opt);
    return r < 0 ? (int) fail() : r;
}

int b_execl(const char *path, const char *arg, ...)
{
    /* only used by popen: sh -c cmd */
    va_list ap;
    const char *a[8];
    int n = 0;

    a[n++] = arg;
    va_start(ap, arg);
    while (n < 7 && (a[n] = va_arg(ap, const char *)))
        n++;
    va_end(ap);
    a[n] = NULL;
    execv(path, (char *const *) a);
    return (int) fail();
}

void b__exit(int code)
{
    _exit(code);
}

void b_abort(void)
{
    abort();
}

/* brk heap: a large anonymous mapping */
void *b_sbrk(long inc)
{
    static char *base, *cur;
    static const size_t size = 256u << 20;

    if (!base) {
        base = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (base == MAP_FAILED) {
            base = NULL;
            b_errno = 12;
            return (void *) -1;
        }
        cur = base;
    }
    if (inc < 0 ? (size_t) -inc > (size_t) (cur - base) : (size_t) inc > size - (size_t) (cur - base)) {
        b_errno = 12;
        return (void *) -1;
    }
    cur += inc;
    return cur - inc;
}

#define LX_MAP_SHARED    1
#define LX_MAP_PRIVATE   2
#define LX_MAP_FIXED     0x10
#define LX_MAP_ANONYMOUS 0x20

void *b_mmap(void *addr, size_t len, int prot, int flags, int fd, long off)
{
    int h = 0;
    void *r;

    if (flags & LX_MAP_SHARED) h |= MAP_SHARED;
    if (flags & LX_MAP_PRIVATE) h |= MAP_PRIVATE;
    if (flags & LX_MAP_FIXED) h |= MAP_FIXED;
    if (flags & LX_MAP_ANONYMOUS) h |= MAP_ANON;
    r = mmap(addr, len, prot & 7, h, fd, off);
    if (r == MAP_FAILED) {
        fail();
        return (void *) -1;
    }
    return r;
}

int b_munmap(void *addr, size_t len)
{
    return munmap(addr, len) < 0 ? (int) fail() : 0;
}

/* ---- oracle ---- */

int host_snprintf(char *buf, size_t n, const char *fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    return r;
}

double host_strtod(const char *s, char **end)
{
    return strtod(s, end);
}

float host_strtof(const char *s, char **end)
{
    return strtof(s, end);
}

long host_strtol(const char *s, char **end, int base)
{
    return strtol(s, end, base);
}

unsigned long long host_strtoull(const char *s, char **end, int base)
{
    return strtoull(s, end, base);
}

int host_errno(void)
{
    return errno;
}

void host_set_errno(int e)
{
    errno = e;
}

char **host_environ(void)
{
    extern char **environ;
    return environ;
}

long host_timegm(int y, int mon, int d, int h, int m, int s)
{
    struct tm tm;
    memset(&tm, 0, sizeof tm);
    tm.tm_year = y - 1900;
    tm.tm_mon = mon;
    tm.tm_mday = d;
    tm.tm_hour = h;
    tm.tm_min = m;
    tm.tm_sec = s;
    return (long) timegm(&tm);
}

int host_strftime_gm(char *buf, size_t n, const char *fmt, long t)
{
    time_t tt = (time_t) t;
    struct tm tm;
    gmtime_r(&tt, &tm);
    return (int) strftime(buf, n, fmt, &tm);
}

const char *host_tmpdir(void)
{
    const char *t = getenv("TMPDIR");
    return t && *t ? t : "/tmp";
}

int b_getpid(void)
{
    return getpid();
}

#include <regex.h>

/* 1 = match ([*so, *eo)), 0 = no match, -1 = pattern rejected */
int host_regmatch(const char *re, int ext, const char *s, long *so, long *eo)
{
    regex_t r;
    regmatch_t m[1];
    int rc;

    if (regcomp(&r, re, ext ? REG_EXTENDED : 0))
        return -1;
    rc = regexec(&r, s, 1, m, 0);
    regfree(&r);
    if (rc)
        return 0;
    *so = (long) m[0].rm_so;
    *eo = (long) m[0].rm_eo;
    return 1;
}

/* start/libc_start.c isn't linked here */
extern int b___libc_secure;
int b___libc_secure;
