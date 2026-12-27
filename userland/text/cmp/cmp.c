/*
 * cmp - compare two files byte by byte (POSIX, plus -n and -i/skip
 * operands). Exit status: 0 identical, 1 different, 2 trouble.
 */
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int lflag, sflag;

static void usage(void)
{
    fprintf(stderr, "usage: cmp [-l|-s] [-n count] file1 file2 [skip1 [skip2]]\n");
    exit(2);
}

static long long number(const char *s)
{
    char *end;
    long long v = strtoll(s, &end, 0);

    if (*s == '\0' || v < 0) {
        fprintf(stderr, "cmp: invalid number '%s'\n", s);
        exit(2);
    }
    switch (*end) {
    case '\0': break;
    case 'k': case 'K': v *= 1024; end++; break;
    case 'm': case 'M': v *= 1024 * 1024; end++; break;
    case 'b': v *= 512; end++; break;
    default: break;
    }
    if (*end != '\0') {
        fprintf(stderr, "cmp: invalid number '%s'\n", s);
        exit(2);
    }
    return v;
}

static FILE *open_file(const char *name)
{
    FILE *f = strcmp(name, "-") == 0 ? stdin : fopen(name, "r");

    if (f == NULL) {
        if (!sflag)
            fprintf(stderr, "cmp: %s: %s\n", name, strerror(errno));
        exit(2);
    }
    return f;
}

static void skip(FILE *f, const char *name, long long n)
{
    while (n-- > 0) {
        if (getc(f) == EOF) {
            if (ferror(f)) {
                if (!sflag)
                    fprintf(stderr, "cmp: %s: %s\n", name, strerror(errno));
                exit(2);
            }
            return;
        }
    }
}

int main(int argc, char **argv)
{
    long long limit = -1, skip1 = 0, skip2 = 0, byte = 1, line = 1;
    const char *n1, *n2;
    FILE *f1, *f2;
    int c, differ = 0;
    char *colon;

    while ((c = getopt(argc, argv, "lsn:i:")) != -1) {
        switch (c) {
        case 'l': lflag = 1; break;
        case 's': sflag = 1; break;
        case 'n': limit = number(optarg); break;
        case 'i':
            colon = strchr(optarg, ':');
            if (colon != NULL) {
                *colon = '\0';
                skip2 = number(colon + 1);
                skip1 = number(optarg);
            } else {
                skip1 = skip2 = number(optarg);
            }
            break;
        default: usage();
        }
    }
    if (lflag && sflag) {
        fprintf(stderr, "cmp: options -l and -s are incompatible\n");
        return 2;
    }
    if (argc - optind < 2 || argc - optind > 4)
        usage();
    n1 = argv[optind];
    n2 = argv[optind + 1];
    if (argc - optind > 2)
        skip1 = number(argv[optind + 2]);
    if (argc - optind > 3)
        skip2 = number(argv[optind + 3]);
    if (strcmp(n1, "-") == 0 && strcmp(n2, "-") == 0)
        return 0;
    f1 = open_file(n1);
    f2 = open_file(n2);
    skip(f1, n1, skip1);
    skip(f2, n2, skip2);

    for (; limit < 0 || byte <= limit; byte++) {
        int a = getc(f1), b = getc(f2);

        if (a == EOF || b == EOF) {
            if ((a == EOF && ferror(f1)) || (b == EOF && ferror(f2))) {
                if (!sflag)
                    fprintf(stderr, "cmp: read error: %s\n", strerror(errno));
                return 2;
            }
            if (a == EOF && b == EOF)
                break;
            if (!sflag) {
                fflush(stdout);
                if (byte == 1)
                    fprintf(stderr, "cmp: EOF on %s which is empty\n", a == EOF ? n1 : n2);
                else
                    fprintf(stderr, "cmp: EOF on %s after byte %lld, line %lld\n", a == EOF ? n1 : n2,
                            byte - 1, line);
            }
            return 1;
        }
        if (a != b) {
            differ = 1;
            if (sflag)
                return 1;
            if (!lflag) {
                printf("%s %s differ: char %lld, line %lld\n", n1, n2, byte, line);
                return 1;
            }
            printf("%lld %o %o\n", byte, a, b);
        }
        if (a == '\n')
            line++;
    }
    if (fflush(stdout) != 0)
        return 2;
    return differ;
}
