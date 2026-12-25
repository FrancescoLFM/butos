/* Temporary files and names, realpath and other path helpers */

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
#include "../stdio/stdio_impl.h"

static unsigned long long tmp_seed;

static void fill_random(char *x, int n)
{
    static const char chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    int i;

    if (!tmp_seed) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        tmp_seed = (unsigned long long) ts.tv_nsec ^ ((unsigned long long) ts.tv_sec << 20) ^
                   ((unsigned long long) getpid() << 40) ^ (unsigned long long) (size_t) x;
    }
    for (i = 0; i < n; i++) {
        tmp_seed = tmp_seed * 6364136223846793005ULL + 1442695040888963407ULL;
        x[i] = chars[(tmp_seed >> 33) % 62];
    }
}

/* Replaces the six X before `suffix` characters and tries `make` until it succeeds */
static int try_template(char *tmpl, int suffix, int (*make)(const char *, int), int flags)
{
    size_t len = strlen(tmpl);
    char *x;
    int tries, r;

    if (suffix < 0 || len < (size_t) suffix + 6 ||
        memcmp(tmpl + len - suffix - 6, "XXXXXX", 6)) {
        errno = EINVAL;
        return -1;
    }
    x = tmpl + len - suffix - 6;
    for (tries = 0; tries < 100; tries++) {
        fill_random(x, 6);
        r = make(tmpl, flags);
        if (r >= 0 || errno != EEXIST)
            return r;
    }
    memcpy(x, "XXXXXX", 6);
    errno = EEXIST;
    return -1;
}

static int make_file(const char *path, int flags)
{
    return open(path, O_RDWR | O_CREAT | O_EXCL | flags, 0600);
}

static int make_dir(const char *path, int flags)
{
    (void) flags;
    return mkdir(path, 0700);
}

int mkostemp(char *tmpl, int flags)
{
    return try_template(tmpl, 0, make_file, flags & ~O_ACCMODE);
}

int mkstemp(char *tmpl)
{
    return try_template(tmpl, 0, make_file, 0);
}

int mkstemps(char *tmpl, int suffix)
{
    return try_template(tmpl, suffix, make_file, 0);
}

char *mkdtemp(char *tmpl)
{
    return try_template(tmpl, 0, make_dir, 0) < 0 ? NULL : tmpl;
}

static int probe(const char *path, int flags)
{
    struct stat st;
    (void) flags;
    if (stat(path, &st) == 0) {
        errno = EEXIST;
        return -1;
    }
    return 0;
}

char *mktemp(char *tmpl)
{
    if (try_template(tmpl, 0, probe, 0) < 0)
        *tmpl = 0;
    return tmpl;
}

char *tmpnam(char *buf)
{
    static char internal[L_tmpnam];
    char *s = buf ? buf : internal;

    strcpy(s, P_tmpdir "/tXXXXXX");
    if (try_template(s, 0, probe, 0) < 0)
        return NULL;
    return s;
}

char *tempnam(const char *dir, const char *pfx)
{
    const char *d = getenv("TMPDIR");
    char *s;
    size_t n;

    if (!d || access(d, W_OK))
        d = dir && !access(dir, W_OK) ? dir : P_tmpdir;
    if (!pfx)
        pfx = "tmp.";
    n = strlen(d) + strlen(pfx) + 9;
    s = malloc(n);
    if (!s)
        return NULL;
    snprintf(s, n, "%s/%.2sXXXXXX", d, pfx);
    if (try_template(s, 0, probe, 0) < 0) {
        free(s);
        return NULL;
    }
    return s;
}

FILE *tmpfile(void)
{
    char path[] = P_tmpdir "/fXXXXXX";
    int fd = mkostemp(path, O_CLOEXEC);
    FILE *f;

    if (fd < 0)
        return NULL;
    f = __fdopen_flags(fd, O_RDWR);
    if (!f) {
        close(fd);
        unlink(path);
        return NULL;
    }
    /* remove it now if the file system allows it, else on fclose */
    if (unlink(path) < 0)
        f->tmpname = strdup(path);
    return f;
}

char *realpath(const char *restrict path, char *restrict resolved)
{
    char work[PATH_MAX], out[PATH_MAX], link[PATH_MAX];
    size_t olen = 0;
    int links = 0;
    char *p;
    struct stat st;

    if (!path) {
        errno = EINVAL;
        return NULL;
    }
    if (!*path) {
        errno = ENOENT;
        return NULL;
    }
    if (strlen(path) >= sizeof work) {
        errno = ENAMETOOLONG;
        return NULL;
    }
    strcpy(work, path);
    if (work[0] != '/') {
        if (!getcwd(out, sizeof out))
            return NULL;
        olen = strlen(out);
        if (olen == 1)
            olen = 0;   /* "/" */
    }
    p = work;
    for (;;) {
        char *comp, *next;
        size_t clen;

        while (*p == '/')
            p++;
        if (!*p)
            break;
        comp = p;
        next = strchrnul(p, '/');
        clen = (size_t) (next - comp);
        p = next;
        if (clen == 1 && comp[0] == '.')
            continue;
        if (clen == 2 && comp[0] == '.' && comp[1] == '.') {
            while (olen && out[olen - 1] != '/')
                olen--;
            if (olen)
                olen--;
            continue;
        }
        if (olen + clen + 2 > sizeof out) {
            errno = ENAMETOOLONG;
            return NULL;
        }
        out[olen++] = '/';
        memcpy(out + olen, comp, clen);
        olen += clen;
        out[olen] = 0;
        if (lstat(out, &st) < 0)
            return NULL;
        if (S_ISLNK(st.st_mode)) {
            ssize_t n = readlink(out, link, sizeof link - 1);
            size_t rest = strlen(p);
            if (n < 0)
                return NULL;
            if (++links > SYMLOOP_MAX) {
                errno = ELOOP;
                return NULL;
            }
            if ((size_t) n + rest + 2 > sizeof work) {
                errno = ENAMETOOLONG;
                return NULL;
            }
            link[n] = 0;
            /* new work = link + rest */
            memmove(work + n, p, rest + 1);
            memcpy(work, link, (size_t) n);
            p = work;
            if (link[0] == '/')
                olen = 0;
            else {
                while (olen && out[olen - 1] != '/')
                    olen--;
                if (olen)
                    olen--;
            }
            continue;
        }
        if (*p && !S_ISDIR(st.st_mode)) {
            errno = ENOTDIR;
            return NULL;
        }
    }
    if (!olen)
        out[olen++] = '/';
    out[olen] = 0;
    if (!resolved) {
        resolved = strdup(out);
        return resolved;
    }
    strcpy(resolved, out);
    return resolved;
}

int getsubopt(char **opt, char *const *keys, char **val)
{
    char *s = *opt;
    int i;

    *val = NULL;
    *opt = strchr(s, ',');
    if (*opt)
        *(*opt)++ = 0;
    else
        *opt = s + strlen(s);
    for (i = 0; keys[i]; i++) {
        size_t l = strlen(keys[i]);
        if (strncmp(keys[i], s, l))
            continue;
        if (s[l] == '=')
            *val = s + l + 1;
        else if (s[l])
            continue;
        return i;
    }
    *val = s;
    return -1;
}

int posix_openpt(int flags)
{
    (void) flags;
    errno = ENOSYS;
    return -1;
}

int grantpt(int fd)
{
    (void) fd;
    errno = ENOSYS;
    return -1;
}

int unlockpt(int fd)
{
    (void) fd;
    errno = ENOSYS;
    return -1;
}

char *ptsname(int fd)
{
    (void) fd;
    errno = ENOSYS;
    return NULL;
}

int getloadavg(double *a, int n)
{
    int i;
    for (i = 0; i < n && i < 3; i++)
        a[i] = 0;
    return i;
}

static char *cvt(double x, int ndig, int *decpt, int *sign, int f)
{
    static char buf[512];
    char tmp[600];
    int i, n;

    if (ndig < 0)
        ndig = 0;
    if (ndig > 300)
        ndig = 300;
    *sign = x < 0;
    if (x < 0)
        x = -x;
    if (f) {
        snprintf(tmp, sizeof tmp, "%.*f", ndig, x);
        /* digits without the point */
        for (i = 0, n = 0; tmp[i]; i++)
            if (tmp[i] != '.')
                buf[n++] = tmp[i];
        buf[n] = 0;
        *decpt = (int) (strchr(tmp, '.') ? (size_t) (strchr(tmp, '.') - tmp) : strlen(tmp));
        /* strip leading zeros */
        for (i = 0; buf[i] == '0' && buf[i + 1]; i++)
            (*decpt)--;
        memmove(buf, buf + i, strlen(buf + i) + 1);
        if (x == 0)
            *decpt = 0;
        return buf;
    }
    snprintf(tmp, sizeof tmp, "%.*e", ndig ? ndig - 1 : 0, x);
    for (i = 0, n = 0; tmp[i] && tmp[i] != 'e'; i++)
        if (tmp[i] != '.')
            buf[n++] = tmp[i];
    buf[n] = 0;
    *decpt = x == 0 ? 0 : atoi(strchr(tmp, 'e') + 1) + 1;
    return buf;
}

char *ecvt(double x, int n, int *decpt, int *sign)
{
    return cvt(x, n, decpt, sign, 0);
}

char *fcvt(double x, int n, int *decpt, int *sign)
{
    return cvt(x, n, decpt, sign, 1);
}

char *gcvt(double x, int n, char *buf)
{
    sprintf(buf, "%.*g", n, x);
    return buf;
}
