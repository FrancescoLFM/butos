/*
 * mktemp [-dqu] [-p dir | -t] [template]: create a unique temporary file
 * (or directory with -d) and print its name. The template ends in at
 * least three X (default tmp.XXXXXXXXXX); without a slash it is created
 * in $TMPDIR, -p dir or /tmp (for the default template or with -t).
 * -u only prints a name, -q hides error messages.
 */

#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "cu.h"

#define USAGE "mktemp [-dqu] [-p dir | -t] [template]"

static const char chars[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";

int main(int argc, char *argv[])
{
    int c, dir = 0, quiet = 0, dry = 0, use_tmpdir = 0;
    const char *tmpdir = NULL, *tmpl = "tmp.XXXXXXXXXX";
    char *path, *x;
    size_t nx;
    struct timespec ts;
    unsigned long seed;

    while ((c = getopt(argc, argv, "dp:qtu")) != -1) {
        switch (c) {
        case 'd': dir = 1; break;
        case 'p': tmpdir = optarg; use_tmpdir = 1; break;
        case 'q': quiet = 1; break;
        case 't': use_tmpdir = 1; break;
        case 'u': dry = 1; break;
        default: cu_usage(1, USAGE);
        }
    }
    if (argc - optind > 1)
        cu_usage(1, USAGE);
    if (optind < argc)
        tmpl = argv[optind];
    else
        use_tmpdir = 1;
    if (use_tmpdir) {
        if (strchr(tmpl, '/')) {
            if (!quiet)
                warnx("invalid template '%s': contains a slash", tmpl);
            return 1;
        }
        if (tmpdir == NULL || *tmpdir == '\0')
            tmpdir = getenv("TMPDIR");
        if (tmpdir == NULL || *tmpdir == '\0')
            tmpdir = "/tmp";
        path = cu_join(tmpdir, tmpl);
    } else {
        path = cu_xstrdup(tmpl);
    }
    nx = 0;
    for (x = path + strlen(path); x > path && x[-1] == 'X'; x--)
        nx++;
    if (nx < 3) {
        if (!quiet)
            warnx("too few X's in template '%s'", tmpl);
        return 1;
    }

    clock_gettime(CLOCK_MONOTONIC, &ts);
    seed = (unsigned long) ts.tv_nsec ^ ((unsigned long) ts.tv_sec << 16) ^ ((unsigned long) getpid() << 8);
    for (int tries = 0; tries < 1000; tries++) {
        int r;
        struct stat st;
        for (size_t i = 0; i < nx; i++) {
            seed = seed * 1103515245 + 12345;
            x[i] = chars[(seed >> 16) % (sizeof chars - 1)];
        }
        if (dry)
            r = lstat(path, &st) == 0 ? (errno = EEXIST, -1) : 0;
        else if (dir)
            r = mkdir(path, 0700);
        else {
            r = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
            if (r >= 0)
                r = close(r);
        }
        if (r == 0) {
            puts(path);
            return cu_finish(0);
        }
        if (errno != EEXIST)
            break;
    }
    if (!quiet)
        warn("failed to create %s '%s'", dir ? "directory" : "file", path);
    return 1;
}
