/* I/O helpers: full writes, fd to fd copies, input operands, prompts */

#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

extern const char *__progname;

int cu_write_all(int fd, const void *buf, size_t len)
{
    const char *p = buf;

    while (len > 0) {
        ssize_t n = write(fd, p, len);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        p += n;
        len -= (size_t) n;
    }
    return 0;
}

int cu_copy_fd(int in, int out)
{
    static char buf[32768];

    for (;;) {
        ssize_t n = read(in, buf, sizeof buf);
        if (n == 0)
            return 0;
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (cu_write_all(out, buf, (size_t) n) < 0)
            return -2;
    }
}

int cu_open_in(const char *path)
{
    if (strcmp(path, "-") == 0)
        return STDIN_FILENO;
    return open(path, O_RDONLY);
}

void cu_close_in(int fd)
{
    if (fd != STDIN_FILENO)
        close(fd);
}

int cu_confirm(const char *fmt, ...)
{
    va_list ap;
    char line[64];
    int yes;

    fprintf(stderr, "%s: ", __progname);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fflush(stderr);
    if (fgets(line, sizeof line, stdin) == NULL)
        return 0;
    yes = line[0] == 'y' || line[0] == 'Y';
    /* Swallow the rest of a long answer */
    while (strchr(line, '\n') == NULL && fgets(line, sizeof line, stdin) != NULL)
        ;
    return yes;
}

void cu_usage(int status, const char *text)
{
    fprintf(stderr, "usage: %s\n", text);
    exit(status);
}

int cu_finish(int status)
{
    if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, "%s: write error: %s\n", __progname, strerror(errno));
        return 1;
    }
    return status;
}

FILE *cu_fopen_in(const char *path)
{
    FILE *f = strcmp(path, "-") == 0 ? stdin : fopen(path, "r");

    if (f == NULL)
        warn("%s", path);
    return f;
}

void cu_fclose_in(FILE *f)
{
    if (f != stdin)
        fclose(f);
    else
        clearerr(stdin);
}

char *cu_slurp(const char *path, size_t *len)
{
    int fd = cu_open_in(path);
    size_t n = 0, cap = 65536;
    char *buf;
    ssize_t r;

    if (fd < 0) {
        warn("%s", path);
        return NULL;
    }
    buf = cu_xmalloc(cap + 1);
    while ((r = read(fd, buf + n, cap - n)) > 0) {
        n += (size_t) r;
        if (n == cap) {
            cap *= 2;
            buf = realloc(buf, cap + 1);
            if (buf == NULL)
                err(1, NULL);
        }
    }
    cu_close_in(fd);
    if (r < 0) {
        warn("%s", path);
        free(buf);
        return NULL;
    }
    buf[n] = '\0';
    *len = n;
    return buf;
}
