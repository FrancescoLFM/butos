/*
 * wc [-c|-m] [-lw] [file...]: count lines, words and bytes (-c) or
 * characters (-m, UTF-8). Default -lwc; with several files a total line
 * is printed. Columns are aligned to the widest number.
 */

#include <ctype.h>
#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

struct counts {
    long long lines, words, bytes, chars;
    const char *name;
    int ok;
};

static int want_l, want_w, want_c, want_m;

static int count(int fd, struct counts *c)
{
    static unsigned char buf[32768];
    int in_word = 0;
    ssize_t n;

    while ((n = read(fd, buf, sizeof buf)) > 0) {
        c->bytes += n;
        for (ssize_t i = 0; i < n; i++) {
            unsigned char ch = buf[i];
            if (ch == '\n')
                c->lines++;
            if ((ch & 0xc0) != 0x80)
                c->chars++;
            if (isspace(ch)) {
                in_word = 0;
            } else if (!in_word) {
                in_word = 1;
                c->words++;
            }
        }
    }
    return n < 0 ? -1 : 0;
}

static int digits(long long v)
{
    int d = 1;

    while (v >= 10) {
        v /= 10;
        d++;
    }
    return d;
}

static void print(const struct counts *c, int width)
{
    const char *sep = "";

    if (want_l) {
        printf("%s%*lld", sep, width, c->lines);
        sep = " ";
    }
    if (want_w) {
        printf("%s%*lld", sep, width, c->words);
        sep = " ";
    }
    if (want_c) {
        printf("%s%*lld", sep, width, c->bytes);
        sep = " ";
    }
    if (want_m)
        printf("%s%*lld", sep, width, c->chars);
    if (c->name)
        printf(" %s", c->name);
    putchar('\n');
}

int main(int argc, char *argv[])
{
    struct counts *v, total = { .name = "total" };
    int c, n, status = 0, width = 1, fields;

    while ((c = getopt(argc, argv, "clmw")) != -1) {
        switch (c) {
        case 'c': want_c = 1; want_m = 0; break;
        case 'l': want_l = 1; break;
        case 'm': want_m = 1; want_c = 0; break;
        case 'w': want_w = 1; break;
        default: cu_usage(1, "wc [-c|-m] [-lw] [file...]");
        }
    }
    if (!want_l && !want_w && !want_c && !want_m)
        want_l = want_w = want_c = 1;
    fields = want_l + want_w + want_c + want_m;

    n = argc - optind;
    v = calloc((size_t) (n ? n : 1), sizeof *v);
    if (v == NULL)
        err(1, NULL);
    if (n == 0) {
        if (count(STDIN_FILENO, &v[0]) < 0) {
            warn("stdin");
            status = 1;
        }
        v[0].ok = 1;
        n = 1;
    } else {
        for (int i = 0; i < n; i++) {
            const char *path = argv[optind + i];
            int fd = cu_open_in(path);
            v[i].name = path;
            if (fd < 0) {
                warn("%s", path);
                status = 1;
                continue;
            }
            if (count(fd, &v[i]) < 0) {
                warn("%s", path);
                status = 1;
            } else {
                v[i].ok = 1;
            }
            cu_close_in(fd);
        }
    }
    for (int i = 0; i < n; i++) {
        total.lines += v[i].lines;
        total.words += v[i].words;
        total.bytes += v[i].bytes;
        total.chars += v[i].chars;
    }
    if (fields > 1 || n > 1) {
        long long m = 0;
        if (want_l && total.lines > m) m = total.lines;
        if (want_w && total.words > m) m = total.words;
        if (want_c && total.bytes > m) m = total.bytes;
        if (want_m && total.chars > m) m = total.chars;
        width = digits(m);
    }
    for (int i = 0; i < n; i++)
        if (v[i].ok)
            print(&v[i], width);
    if (n > 1)
        print(&total, width);
    free(v);
    return cu_finish(status);
}
