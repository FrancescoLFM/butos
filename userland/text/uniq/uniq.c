/*
 * uniq - report or filter out repeated adjacent lines (POSIX, plus -i -w
 * -D from GNU).
 */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static int cflag, dflag, uflag, iflag, Dflag;
static long skip_fields, skip_chars, max_chars = -1;

static void usage(void)
{
    fprintf(stderr, "usage: uniq [-c|-d|-D|-u] [-i] [-f fields] [-s chars] [-w chars] [input [output]]\n");
    exit(1);
}

static long number(const char *s)
{
    char *end;
    long v = strtol(s, &end, 10);

    if (*s == '\0' || *end != '\0' || v < 0) {
        fprintf(stderr, "uniq: %s: invalid number\n", s);
        exit(1);
    }
    return v;
}

/* The part of the line that is compared */
static const char *key(const char *s, size_t len, size_t *klen)
{
    const char *e = s + len;

    for (long f = 0; f < skip_fields; f++) {
        while (s < e && (*s == ' ' || *s == '\t'))
            s++;
        while (s < e && *s != ' ' && *s != '\t')
            s++;
    }
    for (long c = 0; c < skip_chars && s < e; c++)
        s++;
    *klen = (size_t) (e - s);
    if (max_chars >= 0 && *klen > (size_t) max_chars)
        *klen = (size_t) max_chars;
    return s;
}

static int same(const char *a, size_t alen, const char *b, size_t blen)
{
    size_t ka, kb;
    const char *pa = key(a, alen, &ka), *pb = key(b, blen, &kb);

    if (ka != kb)
        return 0;
    if (iflag) {
        for (size_t i = 0; i < ka; i++)
            if (tolower((unsigned char) pa[i]) != tolower((unsigned char) pb[i]))
                return 0;
        return 1;
    }
    return memcmp(pa, pb, ka) == 0;
}

static void emit(FILE *out, const char *s, size_t len, long count)
{
    if (dflag && count < 2)
        return;
    if (uflag && count > 1)
        return;
    if (cflag)
        fprintf(out, "%7ld ", count);
    fwrite(s, 1, len, out);
    putc('\n', out);
}

int main(int argc, char **argv)
{
    FILE *in = stdin, *out = stdout;
    char *prev = NULL, *line = NULL;
    size_t prevcap = 0, cap = 0, prevlen = 0;
    long count = 0;
    ssize_t n;
    int c;

    while ((c = getopt(argc, argv, "cdDuif:s:w:")) != -1) {
        switch (c) {
        case 'c': cflag = 1; break;
        case 'd': dflag = 1; break;
        case 'D': Dflag = 1; break;
        case 'u': uflag = 1; break;
        case 'i': iflag = 1; break;
        case 'f': skip_fields = number(optarg); break;
        case 's': skip_chars = number(optarg); break;
        case 'w': max_chars = number(optarg); break;
        default: usage();
        }
    }
    if (argc - optind > 2)
        usage();
    if (optind < argc && strcmp(argv[optind], "-") != 0) {
        in = fopen(argv[optind], "r");
        if (in == NULL) {
            fprintf(stderr, "uniq: %s: %s\n", argv[optind], strerror(errno));
            return 1;
        }
    }
    if (optind + 1 < argc) {
        out = fopen(argv[optind + 1], "w");
        if (out == NULL) {
            fprintf(stderr, "uniq: %s: %s\n", argv[optind + 1], strerror(errno));
            return 1;
        }
    }

    while ((n = getline(&line, &cap, in)) >= 0) {
        size_t len = (size_t) n;

        if (len > 0 && line[len - 1] == '\n')
            len--;
        if (count > 0 && same(prev, prevlen, line, len)) {
            count++;
            if (Dflag) {
                if (count == 2)
                    emit(out, prev, prevlen, 1);
                fwrite(line, 1, len, out);
                putc('\n', out);
            }
            continue;
        }
        if (count > 0 && !Dflag)
            emit(out, prev, prevlen, count);
        if (len + 1 > prevcap) {
            prevcap = len + 1;
            prev = realloc(prev, prevcap);
            if (prev == NULL) {
                fprintf(stderr, "uniq: out of memory\n");
                return 1;
            }
        }
        memcpy(prev, line, len);
        prevlen = len;
        count = 1;
    }
    if (count > 0 && !Dflag)
        emit(out, prev, prevlen, count);
    if (ferror(in)) {
        fprintf(stderr, "uniq: read error\n");
        return 1;
    }
    if (fflush(out) != 0) {
        fprintf(stderr, "uniq: write error: %s\n", strerror(errno));
        return 1;
    }
    return 0;
}
