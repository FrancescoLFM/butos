/*
 * uptime - tell how long the system has been running
 *
 *   uptime [-p | -s]
 *
 * Reads /proc/uptime and /proc/loadavg; without them uses
 * clock_gettime(CLOCK_MONOTONIC).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sysutil.h"

static void usage(void)
{
    fprintf(stderr, "Usage: uptime [-p | -s]\n"
                    "  -p  pretty format: up 1 hour, 5 minutes\n"
                    "  -s  boot time: yyyy-mm-dd HH:MM:SS\n");
    exit(2);
}

static void plural(int *first, long n, const char *unit)
{
    if (n == 0)
        return;
    printf("%s%ld %s%s", *first ? "" : ", ", n, unit, n == 1 ? "" : "s");
    *first = 0;
}

int main(int argc, char **argv)
{
    int pretty = 0, since = 0;
    double up = 0;
    char *text, load[64] = "0.00, 0.00, 0.00";
    long secs;
    time_t now = time(NULL);
    struct tm tm;
    int nproc = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-p") == 0 || strcmp(argv[i], "--pretty") == 0)
            pretty = 1;
        else if (strcmp(argv[i], "-s") == 0 || strcmp(argv[i], "--since") == 0)
            since = 1;
        else
            usage();
    }
    if ((text = read_file("/proc/uptime", NULL)) != NULL) {
        up = strtod(text, NULL);
        free(text);
    } else {
        struct timespec ts;

        if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0) {
            perror("uptime");
            return 1;
        }
        up = (double) ts.tv_sec + ts.tv_nsec / 1e9;
    }
    if ((text = read_file("/proc/loadavg", NULL)) != NULL) {
        double a, b, c;
        int run, total;

        if (sscanf(text, "%lf %lf %lf %d/%d", &a, &b, &c, &run, &total) == 5) {
            snprintf(load, sizeof(load), "%.2f, %.2f, %.2f", a, b, c);
            nproc = total;
        }
        free(text);
    }
    secs = (long) up;
    if (since) {
        time_t boot = now - secs;

        gmtime_r(&boot, &tm);
        printf("%04d-%02d-%02d %02d:%02d:%02d\n", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
               tm.tm_hour, tm.tm_min, tm.tm_sec);
        return 0;
    }
    if (pretty) {
        int first = 1;

        printf("up ");
        plural(&first, secs / 604800, "week");
        plural(&first, secs / 86400 % 7, "day");
        plural(&first, secs / 3600 % 24, "hour");
        plural(&first, secs / 60 % 60, "minute");
        if (first)
            printf("%ld second%s", secs, secs == 1 ? "" : "s");
        putchar('\n');
        return 0;
    }
    gmtime_r(&now, &tm);
    printf(" %02d:%02d:%02d up ", tm.tm_hour, tm.tm_min, tm.tm_sec);
    if (secs >= 86400)
        printf("%ld day%s, ", secs / 86400, secs / 86400 == 1 ? "" : "s");
    if (secs % 86400 >= 3600)
        printf("%2ld:%02ld, ", secs % 86400 / 3600, secs % 3600 / 60);
    else
        printf("%ld min, ", secs % 3600 / 60);
    if (nproc > 0)
        printf(" %d process%s, ", nproc, nproc == 1 ? "" : "es");
    printf(" load average: %s\n", load);
    return 0;
}
