/*
 * date [-uR] [-I] [-d string | -r file] [+format]
 * date [-u] -s string
 * date [-u] MMDDhhmm[[CC]YY]
 * Prints the date (always UTC on butos) with strftime formats, or sets
 * the system clock. -d accepts "@epoch", "YYYY-MM-DD[ HH:MM[:SS]]",
 * "HH:MM[:SS]", "now", "yesterday", "tomorrow".
 */

#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "cu.h"

#define USAGE "date [-uRI] [-d string | -r file] [+format]\n       date [-u] -s string | MMDDhhmm[[CC]YY]"

static int set_clock(time_t t)
{
    struct timespec ts = { .tv_sec = t, .tv_nsec = 0 };

    if (clock_settime(CLOCK_REALTIME, &ts) < 0) {
        warn("cannot set date");
        return -1;
    }
    return 0;
}

int main(int argc, char *argv[])
{
    const char *fmt = "%a %b %e %H:%M:%S %Z %Y", *set = NULL;
    time_t t = time(NULL);
    int c, have_time = 0;
    struct stat st;
    struct tm tm;
    char *buf;
    size_t cap;

    setenv("TZ", "UTC0", 1);
    while ((c = getopt(argc, argv, "d:IRr:s:u")) != -1) {
        switch (c) {
        case 'd':
            if (cu_parse_date(optarg, &t) < 0)
                errx(1, "invalid date '%s'", optarg);
            have_time = 1;
            break;
        case 'I': fmt = "%Y-%m-%d"; break;
        case 'R': fmt = "%a, %d %b %Y %H:%M:%S +0000"; break;
        case 'r':
            if (stat(optarg, &st) < 0)
                err(1, "%s", optarg);
            t = st.st_mtime;
            have_time = 1;
            break;
        case 's': set = optarg; break;
        case 'u': break;
        default: cu_usage(1, USAGE);
        }
    }

    if (set) {
        if (cu_parse_date(set, &t) < 0)
            errx(1, "invalid date '%s'", set);
        if (set_clock(t) < 0)
            return 1;
    }
    if (optind < argc && argv[optind][0] == '+') {
        fmt = argv[optind] + 1;
        optind++;
    } else if (optind < argc && !set && !have_time) {
        if (cu_parse_date_operand(argv[optind], &t) < 0)
            errx(1, "invalid date '%s'", argv[optind]);
        if (set_clock(t) < 0)
            return 1;
        optind++;
    }
    if (optind < argc) {
        warnx("extra operand '%s'", argv[optind]);
        cu_usage(1, USAGE);
    }

    gmtime_r(&t, &tm);
    if (*fmt == '\0') {
        putchar('\n');
        return cu_finish(0);
    }
    /* strftime returns 0 both on overflow and for an empty result */
    for (cap = 256;; cap *= 2) {
        size_t n;
        buf = cu_xmalloc(cap);
        n = strftime(buf, cap, fmt, &tm);
        if (n > 0 || cap > 65536) {
            buf[n] = '\0';
            break;
        }
        free(buf);
    }
    puts(buf);
    free(buf);
    return cu_finish(0);
}
