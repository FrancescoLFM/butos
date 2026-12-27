/*
 * unexpand [-a] [-t tablist] [file...]: convert leading blanks (all
 * blanks with -a or -t) to tabs where they reach a tab stop.
 */

#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "cu.h"

static struct cu_tabs tabs = { 1, { 8 } };
static int all;

static int is_stop(long col)
{
    if (tabs.n == 1)
        return col > 0 && col % tabs.stops[0] == 0;
    for (int i = 0; i < tabs.n; i++)
        if (tabs.stops[i] == col)
            return 1;
    return 0;
}

static void convert(const char *s, size_t n)
{
    long col = 0, bstart = 0;   /* blanks from bstart to col are pending */
    int leading = 1;

    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if ((c == ' ' || c == '\t') && (leading || all)) {
            if (c == '\t') {
                /* A tab absorbs the pending blanks before it */
                putchar('\t');
                col = bstart = cu_next_tab(&tabs, col);
                continue;
            }
            col++;
            if (is_stop(col)) {
                putchar(col - bstart >= 2 ? '\t' : ' ');
                bstart = col;
            }
            continue;
        }
        for (; bstart < col; bstart++)
            putchar(' ');
        putchar(c);
        if (c == '\b')
            col = col > 0 ? col - 1 : 0;
        else if (c == '\t')
            col = cu_next_tab(&tabs, col);
        else
            col++;
        bstart = col;
        leading = 0;
    }
    for (; bstart < col; bstart++)
        putchar(' ');
}

int main(int argc, char *argv[])
{
    int c, status = 0;
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;

    while ((c = getopt(argc, argv, "at:")) != -1) {
        if (c == 'a')
            all = 1;
        else if (c == 't') {
            if (cu_parse_tabs(optarg, &tabs) < 0)
                errx(1, "invalid tab list '%s'", optarg);
            all = 1;
        } else
            cu_usage(1, "unexpand [-a] [-t tablist] [file...]");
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
            convert(line, (size_t) n - (size_t) nl);
            if (nl)
                putchar('\n');
        }
        cu_fclose_in(f);
    }
    free(line);
    return cu_finish(status);
}
