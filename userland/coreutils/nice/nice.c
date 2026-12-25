/*
 * nice [-n increment] utility [argument...]: run utility with a changed
 * scheduling priority. (The butos scheduler has no priorities: nice() is
 * still called so the value is recorded where supported.) Exit status 127
 * if utility is not found, 126 if it can't be run.
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

int main(int argc, char *argv[])
{
    long inc = 10;
    int c, e;

    /* Obsolescent "nice -5 cmd" */
    if (argc > 2 && argv[1][0] == '-' && argv[1][1] >= '0' && argv[1][1] <= '9' &&
        cu_parse_long(argv[1] + 1, &inc) == 0) {
        argv[1] = argv[0];
        argv++;
        argc--;
    }
    while ((c = getopt(argc, argv, "+n:")) != -1) {
        if (c != 'n' || cu_parse_long(optarg, &inc) < 0) {
            if (c == 'n')
                fprintf(stderr, "nice: invalid increment '%s'\n", optarg);
            fprintf(stderr, "usage: nice [-n increment] utility [argument...]\n");
            return 125;
        }
    }
    if (optind >= argc) {
        /* GNU prints the current niceness */
        errno = 0;
        printf("%d\n", nice(0));
        return cu_finish(0);
    }
    errno = 0;
    if (nice((int) inc) == -1 && errno != 0 && errno != ENOSYS && errno != EPERM)
        fprintf(stderr, "nice: cannot set niceness: %s\n", strerror(errno));
    execvp(argv[optind], argv + optind);
    e = errno;
    fprintf(stderr, "nice: %s: %s\n", argv[optind], strerror(e));
    return e == ENOENT ? 127 : 126;
}
