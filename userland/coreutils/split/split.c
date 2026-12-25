/*
 * split [-l lines | -b bytes] [-a length] [-d] [file [prefix]]
 * Splits file (stdin) into pieces named prefix (x) followed by a suffix
 * of length (2) letters (aa, ab, ...) or digits with -d. Pieces have 1000
 * lines by default; -b takes a byte count with k/m suffixes.
 */

#include <err.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

#define USAGE "split [-l lines | -b bytes] [-a length] [-d] [file [prefix]]"

static const char *prefix = "x";
static long suffix_len = 2;
static int digits;
static long long piece;
static int out = -1;

static void open_next(void)
{
    char *name = cu_xmalloc(strlen(prefix) + (size_t) suffix_len + 1), *s;
    long long v = piece++;
    int base = digits ? 10 : 26;

    if (out >= 0 && close(out) < 0)
        err(1, "close");
    strcpy(name, prefix);
    s = name + strlen(prefix);
    for (long i = suffix_len; i-- > 0;) {
        s[i] = (char) (digits ? '0' + v % base : 'a' + v % base);
        v /= base;
    }
    s[suffix_len] = '\0';
    if (v > 0)
        errx(1, "output file suffixes exhausted");
    out = open(name, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (out < 0)
        err(1, "%s", name);
    free(name);
}

int main(int argc, char *argv[])
{
    long long lines = 1000, bytes = 0, left;
    int c, in, by_bytes = 0;
    static char buf[32768];
    ssize_t n;

    while ((c = getopt(argc, argv, "a:b:dl:")) != -1) {
        switch (c) {
        case 'a':
            if (cu_parse_long(optarg, &suffix_len) < 0 || suffix_len < 1)
                errx(1, "invalid suffix length '%s'", optarg);
            break;
        case 'b': {
            char tmp[64];
            size_t l = strlen(optarg);
            /* k and m are 1024 based like K and M */
            snprintf(tmp, sizeof tmp, "%s", optarg);
            if (l > 0 && (tmp[l - 1] == 'k' || tmp[l - 1] == 'm'))
                tmp[l - 1] = tmp[l - 1] == 'k' ? 'K' : 'M';
            if (cu_parse_size(tmp, &bytes) < 0 || bytes < 1)
                errx(1, "invalid number of bytes '%s'", optarg);
            by_bytes = 1;
            break;
        }
        case 'd': digits = 1; break;
        case 'l':
            if (cu_parse_size(optarg, &lines) < 0 || lines < 1)
                errx(1, "invalid number of lines '%s'", optarg);
            by_bytes = 0;
            break;
        default: cu_usage(1, USAGE);
        }
    }
    if (argc - optind > 2)
        cu_usage(1, USAGE);
    in = cu_open_in(optind < argc ? argv[optind] : "-");
    if (in < 0)
        err(1, "%s", argv[optind]);
    if (argc - optind == 2)
        prefix = argv[optind + 1];

    left = 0;
    while ((n = read(in, buf, sizeof buf)) > 0) {
        char *p = buf;
        while (n > 0) {
            size_t take;
            if (left == 0) {
                open_next();
                left = by_bytes ? bytes : lines;
            }
            if (by_bytes) {
                take = (long long) n < left ? (size_t) n : (size_t) left;
                left -= (long long) take;
            } else {
                take = 0;
                while (take < (size_t) n && left > 0)
                    if (p[take++] == '\n')
                        left--;
            }
            if (cu_write_all(out, p, take) < 0)
                err(1, "write");
            p += take;
            n -= (ssize_t) take;
        }
    }
    if (n < 0)
        err(1, "read");
    if (out >= 0 && close(out) < 0)
        err(1, "close");
    return 0;
}
