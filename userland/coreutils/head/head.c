/*
 * head [-n [-]count | -c [-]count | -count] [-qv] [file...]
 * First count lines (default 10) or bytes of each file; a negative count
 * prints everything but the last count lines/bytes. With several files
 * each one gets a "==> name <==" header (-q never, -v always).
 */

#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

#define USAGE "head [-n [-]count | -c [-]count] [-qv] [file...]"

static int bytes_mode, all_but;
static long long count = 10;

static int head_fd(int fd)
{
    static char buf[16384];
    long long left = count;
    ssize_t n = 0;

    if (all_but) {
        size_t len = 0, cap = 65536, cut;
        char *data = cu_xmalloc(cap);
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
        if (bytes_mode) {
            cut = (long long) len > count ? len - (size_t) count : 0;
        } else {
            /* Keep the first (lines - count) lines, a final partial line counts */
            long long lines = 0, keep;
            for (size_t i = 0; i < len; i++)
                lines += data[i] == '\n';
            if (len > 0 && data[len - 1] != '\n')
                lines++;
            keep = lines - count;
            cut = 0;
            while (keep > 0 && cut < len) {
                char *nl = memchr(data + cut, '\n', len - cut);
                cut = nl ? (size_t) (nl - data) + 1 : len;
                keep--;
            }
        }
        fwrite(data, 1, cut, stdout);
        free(data);
        return 0;
    }

    while (left > 0 && (n = read(fd, buf, sizeof buf)) > 0) {
        size_t take = (size_t) n;
        if (bytes_mode) {
            if ((long long) take > left)
                take = (size_t) left;
            left -= (long long) take;
        } else {
            size_t i;
            for (i = 0; i < (size_t) n && left > 0; i++)
                if (buf[i] == '\n')
                    left--;
            take = i;
        }
        fwrite(buf, 1, take, stdout);
    }
    return n < 0 ? -1 : 0;
}

static void parse_count(const char *s)
{
    if (*s == '-') {
        all_but = 1;
        s++;
    } else {
        all_but = 0;
        if (*s == '+')
            s++;
    }
    if (cu_parse_size(s, &count) < 0)
        errx(1, "invalid number of %s: '%s'", bytes_mode ? "bytes" : "lines", s);
}

int main(int argc, char *argv[])
{
    int c, status = 0, headers = -1, first = 1;
    const char *count_arg = NULL;

    /* Obsolescent -count */
    if (argc > 1 && argv[1][0] == '-' && argv[1][1] >= '0' && argv[1][1] <= '9') {
        count_arg = argv[1] + 1;
        argv[1] = argv[0];
        argv++;
        argc--;
    }
    while ((c = getopt(argc, argv, "c:n:qv")) != -1) {
        switch (c) {
        case 'c': bytes_mode = 1; count_arg = optarg; break;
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
    if (headers < 0)
        headers = argc - optind > 1;

    for (int i = optind; i < argc; i++) {
        int fd = cu_open_in(argv[i]);
        if (fd < 0) {
            warn("%s", argv[i]);
            status = 1;
            continue;
        }
        if (headers) {
            printf("%s==> %s <==\n", first ? "" : "\n",
                   strcmp(argv[i], "-") == 0 ? "standard input" : argv[i]);
        }
        first = 0;
        if (head_fd(fd) < 0) {
            warn("%s", argv[i]);
            status = 1;
        }
        cu_close_in(fd);
    }
    return cu_finish(status);
}
