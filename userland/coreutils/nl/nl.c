/*
 * nl [-b type] [-n format] [-s sep] [-v start] [-i incr] [-w width] [file]
 * Numbers lines. -b a (all), t (non-empty, default), n (none) or pBRE
 * (lines matching the regular expression); -n ln, rn (default) or rz;
 * -s separator (tab), -v first number (1), -i increment (1), -w width (6).
 */

#include <err.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

#define USAGE "nl [-b a|t|n|pBRE] [-n ln|rn|rz] [-s sep] [-v start] [-i incr] [-w width] [file]"

int main(int argc, char *argv[])
{
    int c;
    char type = 't';
    const char *fmt = "rn", *sep = "\t";
    long start = 1, incr = 1, width = 6, num;
    regex_t re;
    FILE *f;
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;

    while ((c = getopt(argc, argv, "b:n:s:v:i:w:")) != -1) {
        switch (c) {
        case 'b':
            type = optarg[0];
            if (type == 'p') {
                if (regcomp(&re, optarg + 1, REG_NOSUB) != 0)
                    errx(1, "invalid regular expression '%s'", optarg + 1);
            } else if (strlen(optarg) != 1 || !strchr("atn", type)) {
                errx(1, "invalid body numbering style '%s'", optarg);
            }
            break;
        case 'n':
            if (strcmp(optarg, "ln") && strcmp(optarg, "rn") && strcmp(optarg, "rz"))
                errx(1, "invalid line numbering format '%s'", optarg);
            fmt = optarg;
            break;
        case 's': sep = optarg; break;
        case 'v':
            if (cu_parse_long(optarg, &start) < 0)
                errx(1, "invalid starting line number '%s'", optarg);
            break;
        case 'i':
            if (cu_parse_long(optarg, &incr) < 0)
                errx(1, "invalid line number increment '%s'", optarg);
            break;
        case 'w':
            if (cu_parse_long(optarg, &width) < 0 || width < 1)
                errx(1, "invalid line number field width '%s'", optarg);
            break;
        default: cu_usage(1, USAGE);
        }
    }
    if (argc - optind > 1)
        cu_usage(1, USAGE);
    f = cu_fopen_in(optind < argc ? argv[optind] : "-");
    if (f == NULL)
        return 1;
    num = start;
    while ((n = getline(&line, &cap, f)) > 0) {
        int has_nl = line[n - 1] == '\n', number;
        if (has_nl)
            line[n - 1] = '\0';
        number = type == 'a' || (type == 't' && line[0] != '\0') ||
                 (type == 'p' && regexec(&re, line, 0, NULL, 0) == 0);
        if (number) {
            if (strcmp(fmt, "ln") == 0)
                printf("%-*ld%s", (int) width, num, sep);
            else if (strcmp(fmt, "rz") == 0)
                printf("%0*ld%s", (int) width, num, sep);
            else
                printf("%*ld%s", (int) width, num, sep);
            num += incr;
        } else {
            printf("%*s%*s", (int) width, "", (int) strlen(sep), "");
        }
        fputs(line, stdout);
        if (has_nl)
            putchar('\n');
    }
    cu_fclose_in(f);
    free(line);
    return cu_finish(0);
}
