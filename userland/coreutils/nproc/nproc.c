/* nproc [--all] [--ignore=n]: number of processors available */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

int main(int argc, char *argv[])
{
    long n = sysconf(_SC_NPROCESSORS_ONLN), ignore = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--all") == 0)
            n = sysconf(_SC_NPROCESSORS_CONF);
        else if (strncmp(argv[i], "--ignore=", 9) == 0 && cu_parse_long(argv[i] + 9, &ignore) == 0)
            ;
        else
            cu_usage(1, "nproc [--all] [--ignore=n]");
    }
    if (n < 1)
        n = 1;
    n -= ignore;
    printf("%ld\n", n < 1 ? 1 : n);
    return cu_finish(0);
}
