/*
 * fold [-bs] [-w width] [file...]: wrap lines longer than width (80)
 * columns. -b counts bytes instead of columns (tab to the next multiple of
 * 8, backspace -1, carriage return 0), -s breaks after the last blank.
 */

#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

static int bytes, spaces;
static long width = 80;

static size_t advance(size_t col, int c)
{
    if (bytes)
        return col + 1;
    if (c == '\t')
        return col + 8 - col % 8;
    if (c == '\b')
        return col > 0 ? col - 1 : 0;
    if (c == '\r')
        return 0;
    return col + 1;
}

static void fold_line(const char *s, size_t n)
{
    char *out = cu_xmalloc(n + 1);
    size_t len = 0, col = 0;

    for (size_t i = 0; i < n; i++) {
        int c = (unsigned char) s[i];
        size_t next = advance(col, c);
        if (next > (size_t) width && len > 0) {
            size_t brk = len;
            if (spaces) {
                for (size_t k = len; k-- > 0;) {
                    if (out[k] == ' ' || out[k] == '\t') {
                        brk = k + 1;
                        break;
                    }
                }
            }
            fwrite(out, 1, brk, stdout);
            putchar('\n');
            memmove(out, out + brk, len - brk);
            len -= brk;
            col = 0;
            for (size_t k = 0; k < len; k++)
                col = advance(col, (unsigned char) out[k]);
            next = advance(col, c);
        }
        out[len++] = (char) c;
        col = next;
    }
    fwrite(out, 1, len, stdout);
    free(out);
}

int main(int argc, char *argv[])
{
    int c, status = 0;
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;

    /* Obsolescent -width */
    if (argc > 1 && argv[1][0] == '-' && argv[1][1] >= '0' && argv[1][1] <= '9') {
        if (cu_parse_long(argv[1] + 1, &width) < 0 || width < 1)
            errx(1, "invalid width '%s'", argv[1] + 1);
        argv[1] = argv[0];
        argv++;
        argc--;
    }
    while ((c = getopt(argc, argv, "bsw:")) != -1) {
        switch (c) {
        case 'b': bytes = 1; break;
        case 's': spaces = 1; break;
        case 'w':
            if (cu_parse_long(optarg, &width) < 0 || width < 1)
                errx(1, "invalid width '%s'", optarg);
            break;
        default: cu_usage(1, "fold [-bs] [-w width] [file...]");
        }
    }
    if (optind >= argc)
        argv[--optind] = "-";
    for (int i = optind; i < argc; i++) {
        FILE *f = cu_fopen_in(argv[i]);
        if (f == NULL) {
            status = 1;
            continue;
        }
        while ((n = getline(&line, &cap, f)) > 0) {
            int nl = line[n - 1] == '\n';
            fold_line(line, (size_t) n - (size_t) nl);
            if (nl)
                putchar('\n');
        }
        cu_fclose_in(f);
    }
    free(line);
    return cu_finish(status);
}
