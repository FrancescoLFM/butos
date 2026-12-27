/*
 * comm [-123] file1 file2: compare two sorted files. Column 1 has lines
 * only in file1, column 2 lines only in file2, column 3 lines in both
 * (each column is indented by one tab per earlier column shown); -1, -2,
 * -3 suppress columns.
 */

#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

static int show[4] = { 0, 1, 1, 1 };

static void out(int col, const char *s)
{
    if (!show[col])
        return;
    for (int c = 1; c < col; c++)
        if (show[c])
            putchar('\t');
    fputs(s, stdout);
}

/* Reads a line keeping its newline (adds one when missing) */
static char *next(FILE *f, char **buf, size_t *cap)
{
    ssize_t n = getline(buf, cap, f);

    if (n <= 0)
        return NULL;
    if ((*buf)[n - 1] != '\n') {
        if ((size_t) n + 2 > *cap) {
            *cap = (size_t) n + 2;
            *buf = realloc(*buf, *cap);
            if (*buf == NULL)
                err(1, NULL);
        }
        (*buf)[n] = '\n';
        (*buf)[n + 1] = '\0';
    }
    return *buf;
}

int main(int argc, char *argv[])
{
    int c;
    FILE *f1, *f2;
    char *b1 = NULL, *b2 = NULL, *l1, *l2;
    size_t c1 = 0, c2 = 0;

    while ((c = getopt(argc, argv, "123")) != -1) {
        if (c >= '1' && c <= '3')
            show[c - '0'] = 0;
        else
            cu_usage(1, "comm [-123] file1 file2");
    }
    if (argc - optind != 2)
        cu_usage(1, "comm [-123] file1 file2");
    if (strcmp(argv[optind], "-") == 0 && strcmp(argv[optind + 1], "-") == 0)
        errx(1, "only one file can be standard input");
    f1 = cu_fopen_in(argv[optind]);
    f2 = cu_fopen_in(argv[optind + 1]);
    if (f1 == NULL || f2 == NULL)
        return 1;
    l1 = next(f1, &b1, &c1);
    l2 = next(f2, &b2, &c2);
    while (l1 || l2) {
        int r = !l1 ? 1 : !l2 ? -1 : strcmp(l1, l2);
        if (r < 0) {
            out(1, l1);
            l1 = next(f1, &b1, &c1);
        } else if (r > 0) {
            out(2, l2);
            l2 = next(f2, &b2, &c2);
        } else {
            out(3, l1);
            l1 = next(f1, &b1, &c1);
            l2 = next(f2, &b2, &c2);
        }
    }
    free(b1);
    free(b2);
    return cu_finish(0);
}
