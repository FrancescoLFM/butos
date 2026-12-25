/*
 * tail [-f] [-c number | -n number] [-qv] [file...]
 * tail [+-]number[lcf] [file]       (obsolescent form)
 * Last number (default 10) lines or bytes; +number starts at line/byte
 * number instead. -f keeps reading the files as they grow (polling,
 * ignored for pipes). Several files get "==> name <==" headers.
 */

#include <err.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "cu.h"

#define USAGE "tail [-f] [-c number | -n number] [-qv] [file...]"

static int bytes_mode, from_start, follow;
static long long count = 10;

static void put(const char *buf, size_t n)
{
    if (cu_write_all(STDOUT_FILENO, buf, n) < 0)
        err(1, "write error");
}

static int copy_rest(int fd)
{
    int r = cu_copy_fd(fd, STDOUT_FILENO);

    if (r == -2)
        err(1, "write error");
    return r;
}

/* Offset where the last count lines of data[0..len) start */
static size_t lines_start(const char *data, size_t len, long long n)
{
    size_t i = len;

    if (n == 0)
        return len;
    if (i > 0 && data[i - 1] == '\n')
        i--;
    while (i > 0) {
        if (data[i - 1] == '\n' && --n == 0)
            return i;
        i--;
    }
    return 0;
}

/* Seekable regular file, counting from the end */
static int tail_seekable(int fd, off_t size)
{
    static char buf[8192];
    off_t start = 0, pos = size;

    if (bytes_mode) {
        start = size > count ? size - (off_t) count : 0;
    } else if (count == 0) {
        start = size;
    } else {
        long long need = count;
        int found = 0;
        while (pos > 0 && !found) {
            size_t chunk = pos > (off_t) sizeof buf ? sizeof buf : (size_t) pos;
            pos -= (off_t) chunk;
            if (lseek(fd, pos, SEEK_SET) < 0 || read(fd, buf, chunk) != (ssize_t) chunk)
                return -1;
            for (size_t i = chunk; i-- > 0;) {
                if (buf[i] != '\n' || pos + (off_t) i == size - 1)
                    continue;
                if (--need == 0) {
                    start = pos + (off_t) i + 1;
                    found = 1;
                    break;
                }
            }
        }
    }
    if (lseek(fd, start, SEEK_SET) < 0)
        return -1;
    return copy_rest(fd);
}

static int tail_fd(int fd)
{
    struct stat st;

    if (from_start) {
        /* Skip count - 1 lines or bytes, copy the rest */
        static char buf[16384];
        long long skip = count > 0 ? count - 1 : 0;
        ssize_t n;
        while (skip > 0 && (n = read(fd, buf, sizeof buf)) > 0) {
            size_t i = 0;
            if (bytes_mode) {
                i = (long long) n > skip ? (size_t) skip : (size_t) n;
                skip -= (long long) i;
            } else {
                for (; i < (size_t) n && skip > 0; i++)
                    if (buf[i] == '\n')
                        skip--;
            }
            put(buf + i, (size_t) n - i);
        }
        if (skip > 0)
            return 0;
        return copy_rest(fd);
    }

    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && lseek(fd, 0, SEEK_CUR) >= 0)
        return tail_seekable(fd, st.st_size);

    /* Pipe or terminal: keep everything in memory */
    {
        size_t len = 0, cap = 65536, start;
        char *data = cu_xmalloc(cap);
        ssize_t n;
        while ((n = read(fd, data + len, cap - len)) > 0) {
            len += (size_t) n;
            if (len == cap) {
                cap *= 2;
                data = realloc(data, cap);
                if (data == NULL)
                    err(1, NULL);
            }
        }
        if (n < 0) {
            free(data);
            return -1;
        }
        if (bytes_mode)
            start = (long long) len > count ? len - (size_t) count : 0;
        else
            start = lines_start(data, len, count);
        put(data + start, len - start);
        free(data);
    }
    return 0;
}

static void parse_count(const char *s)
{
    from_start = *s == '+';
    if (*s == '+' || *s == '-')
        s++;
    if (cu_parse_size(s, &count) < 0)
        errx(1, "invalid number of %s: '%s'", bytes_mode ? "bytes" : "lines", s);
}

/* Obsolescent "tail -5", "tail +5c", "tail -3f": rewritten in place */
static int obsolescent(int argc, char *argv[])
{
    const char *a;
    char *num;
    size_t len;

    if (argc < 2)
        return 0;
    a = argv[1];
    if ((a[0] != '-' && a[0] != '+') || a[1] < '0' || a[1] > '9')
        return 0;
    len = strspn(a + 1, "0123456789");
    if (strspn(a + 1 + len, "lcf") != strlen(a + 1 + len))
        return 0;
    num = cu_xmalloc(len + 2);
    num[0] = a[0];
    memcpy(num + 1, a + 1, len);
    num[len + 1] = '\0';
    for (const char *p = a + 1 + len; *p; p++) {
        if (*p == 'c')
            bytes_mode = 1;
        else if (*p == 'f')
            follow = 1;
    }
    parse_count(num);
    free(num);
    return 1;
}

int main(int argc, char *argv[])
{
    int c, status = 0, headers = -1, nfiles, last = -1;
    int *fds;
    const char *count_arg = NULL;

    if (obsolescent(argc, argv)) {
        argv[1] = argv[0];
        argv++;
        argc--;
    }
    while ((c = getopt(argc, argv, "c:fn:qv")) != -1) {
        switch (c) {
        case 'c': bytes_mode = 1; count_arg = optarg; break;
        case 'f': follow = 1; break;
        case 'n': bytes_mode = 0; count_arg = optarg; break;
        case 'q': headers = 0; break;
        case 'v': headers = 1; break;
        default: cu_usage(1, USAGE);
        }
    }
    if (count_arg)
        parse_count(count_arg);
    if (optind >= argc)
        argv[--optind] = "-";
    nfiles = argc - optind;
    if (headers < 0)
        headers = nfiles > 1;
    fds = cu_xmalloc((size_t) nfiles * sizeof *fds);

    for (int i = 0; i < nfiles; i++) {
        const char *name = argv[optind + i];
        fds[i] = cu_open_in(name);
        if (fds[i] < 0) {
            warn("%s", name);
            status = 1;
            continue;
        }
        if (headers) {
            char h[512];
            int n = snprintf(h, sizeof h, "%s==> %s <==\n", last < 0 ? "" : "\n",
                             strcmp(name, "-") == 0 ? "standard input" : name);
            put(h, (size_t) n);
        }
        last = i;
        if (tail_fd(fds[i]) < 0) {
            warn("%s", name);
            status = 1;
        }
    }

    if (follow) {
        struct stat st;
        int any = 0;
        /* POSIX: -f is ignored when standard input is a pipe */
        for (int i = 0; i < nfiles; i++) {
            if (fds[i] < 0 || (fstat(fds[i], &st) == 0 && S_ISFIFO(st.st_mode))) {
                if (fds[i] >= 0)
                    cu_close_in(fds[i]);
                fds[i] = -1;
            } else {
                any = 1;
            }
        }
        while (any) {
            static char buf[8192];
            struct timespec ts = { 0, 250000000 };
            int got = 0;
            for (int i = 0; i < nfiles; i++) {
                ssize_t n;
                off_t pos;
                if (fds[i] < 0)
                    continue;
                /* Truncated file: start over */
                pos = lseek(fds[i], 0, SEEK_CUR);
                if (pos > 0 && fstat(fds[i], &st) == 0 && S_ISREG(st.st_mode) && st.st_size < pos)
                    lseek(fds[i], 0, SEEK_SET);
                while ((n = read(fds[i], buf, sizeof buf)) > 0) {
                    if (headers && last != i) {
                        char h[512];
                        int k = snprintf(h, sizeof h, "\n==> %s <==\n", argv[optind + i]);
                        put(h, (size_t) k);
                        last = i;
                    }
                    put(buf, (size_t) n);
                    got = 1;
                }
            }
            if (!got)
                nanosleep(&ts, NULL);
        }
    }
    return status;
}
