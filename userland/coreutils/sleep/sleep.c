/* sleep time...: suspend for the sum of the durations (fractions and
   s/m/h/d suffixes allowed) */

#include <err.h>
#include <errno.h>
#include <time.h>
#include "cu.h"

int main(int argc, char *argv[])
{
    double total = 0, d;
    struct timespec ts, rem;
    int i = 1;

    if (argc > 1 && argv[1][0] == '-' && argv[1][1] == '-' && argv[1][2] == '\0')
        i++;
    if (i >= argc)
        cu_usage(1, "sleep time...");
    for (; i < argc; i++) {
        if (cu_parse_duration(argv[i], &d) < 0) {
            warnx("invalid time interval '%s'", argv[i]);
            cu_usage(1, "sleep time...");
        }
        total += d;
    }
    if (total > 2147483647.0)
        total = 2147483647.0;
    ts.tv_sec = (time_t) total;
    ts.tv_nsec = (long) ((total - (double) ts.tv_sec) * 1e9);
    while (nanosleep(&ts, &rem) < 0) {
        if (errno != EINTR)
            err(1, "nanosleep");
        ts = rem;
    }
    return 0;
}
