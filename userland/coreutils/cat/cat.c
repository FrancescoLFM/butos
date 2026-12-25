/*
 * cat [-AbeEnstTuv] [file...]: concatenate files ("-" or no operand is
 * standard input). -n numbers lines, -b numbers non-blank lines, -s
 * squeezes runs of blank lines, -v shows non-printing characters (^X,
 * M-x), -E marks line ends with $, -T shows tabs as ^I; -e = -vE,
 * -t = -vT, -A = -vET. -u (unbuffered) is the default anyway.
 */

#include <err.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

static int number, number_nonblank, squeeze, show_np, show_ends, show_tabs;

/* State kept across files, like other cats */
static long line_no;
static int at_line_start = 1, blank_run;

static void out_byte(int c)
{
    if (show_tabs && c == '\t') {
        fputs("^I", stdout);
        return;
    }
    if (show_np && c != '\n' && c != '\t') {
        if (c >= 0x80) {
            fputs("M-", stdout);
            c -= 0x80;
        }
        if (c < 0x20) {
            putchar('^');
            c += '@';
        } else if (c == 0x7f) {
            putchar('^');
            c = '?';
        }
    }
    putchar(c);
}

static int cat_formatted(int fd)
{
    static unsigned char buf[16384];
    ssize_t n;

    while ((n = read(fd, buf, sizeof buf)) > 0) {
        for (ssize_t i = 0; i < n; i++) {
            int c = buf[i];
            if (at_line_start) {
                if (c == '\n') {
                    if (squeeze && blank_run)
                        continue;
                    blank_run = 1;
                    if (number && !number_nonblank)
                        printf("%6ld\t", ++line_no);
                } else {
                    blank_run = 0;
                    if (number || number_nonblank)
                        printf("%6ld\t", ++line_no);
                }
            }
            if (c == '\n') {
                if (show_ends)
                    putchar('$');
                putchar('\n');
                at_line_start = 1;
            } else {
                out_byte(c);
                at_line_start = 0;
            }
        }
    }
    return n < 0 ? -1 : 0;
}

int main(int argc, char *argv[])
{
    int c, status = 0, formatted;

    while ((c = getopt(argc, argv, "AbeEnstTuv")) != -1) {
        switch (c) {
        case 'A': show_np = show_ends = show_tabs = 1; break;
        case 'b': number_nonblank = 1; break;
        case 'e': show_np = show_ends = 1; break;
        case 'E': show_ends = 1; break;
        case 'n': number = 1; break;
        case 's': squeeze = 1; break;
        case 't': show_np = show_tabs = 1; break;
        case 'T': show_tabs = 1; break;
        case 'u': break;
        case 'v': show_np = 1; break;
        default: cu_usage(1, "cat [-AbeEnstTuv] [file...]");
        }
    }
    formatted = number || number_nonblank || squeeze || show_np || show_ends || show_tabs;
    if (optind >= argc)
        argv[--optind] = "-";

    for (int i = optind; i < argc; i++) {
        int fd = cu_open_in(argv[i]), r;

        if (fd < 0) {
            warn("%s", argv[i]);
            status = 1;
            continue;
        }
        if (formatted) {
            r = cat_formatted(fd);
            if (r < 0) {
                warn("%s", argv[i]);
                status = 1;
            }
        } else {
            r = cu_copy_fd(fd, STDOUT_FILENO);
            if (r == -1) {
                warn("%s", argv[i]);
                status = 1;
            } else if (r == -2) {
                warn("write error");
                cu_close_in(fd);
                return 1;
            }
        }
        cu_close_in(fd);
    }
    return cu_finish(status);
}
