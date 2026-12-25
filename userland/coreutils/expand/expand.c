/* expand [-t tablist] [file...]: convert tabs to spaces (stops every 8
   columns, every n with -t n, or at the listed columns with -t a,b,c) */

#include <err.h>
#include <stdio.h>
#include <unistd.h>
#include "cu.h"

int main(int argc, char *argv[])
{
    struct cu_tabs tabs = { 1, { 8 } };
    int c, status = 0;

    while ((c = getopt(argc, argv, "t:")) != -1) {
        if (c != 't')
            cu_usage(1, "expand [-t tablist] [file...]");
        if (cu_parse_tabs(optarg, &tabs) < 0)
            errx(1, "invalid tab list '%s'", optarg);
    }
    if (optind >= argc)
        argv[--optind] = "-";
    for (int i = optind; i < argc; i++) {
        FILE *f = cu_fopen_in(argv[i]);
        long col = 0;
        if (f == NULL) {
            status = 1;
            continue;
        }
        while ((c = getc(f)) != EOF) {
            if (c == '\t') {
                long next = cu_next_tab(&tabs, col);
                while (col < next) {
                    putchar(' ');
                    col++;
                }
                continue;
            }
            putchar(c);
            if (c == '\n')
                col = 0;
            else if (c == '\b')
                col = col > 0 ? col - 1 : 0;
            else if ((c & 0xc0) != 0x80)
                col++;
        }
        cu_fclose_in(f);
    }
    return cu_finish(status);
}
