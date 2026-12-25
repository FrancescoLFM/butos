/*
 * ln [-fsv] [-L|-P] source [target]
 * ln [-fsv] [-L|-P] source... directory
 * Creates hard links (or symbolic links with -s). -f removes existing
 * targets, -v prints each link. Without a target the link is created in
 * the current directory. File systems without links (FAT) report EPERM.
 */

#include <err.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cu.h"

#define USAGE "ln [-fsv] [-L|-P] source [target]\n       ln [-fsv] [-L|-P] source... directory"

static int force, symbolic, verbose, follow;

static int make_link(const char *src, const char *dst)
{
    struct stat st, ss;
    int r;

    if (!symbolic && (follow ? stat(src, &ss) : lstat(src, &ss)) < 0) {
        warn("%s", src);
        return -1;
    }
    if (lstat(dst, &st) == 0) {
        if (!force) {
            errno = EEXIST;
            warn("%s", dst);
            return -1;
        }
        if (S_ISDIR(st.st_mode)) {
            warnx("%s: cannot overwrite directory", dst);
            return -1;
        }
        if (!symbolic && stat(src, &ss) == 0 && cu_same_file(src, &ss, dst, &st)) {
            warnx("'%s' and '%s' are the same file", src, dst);
            return -1;
        }
        if (unlink(dst) < 0) {
            warn("%s", dst);
            return -1;
        }
    }
    if (symbolic) {
        r = symlink(src, dst);
    } else if (follow) {
        char *real = cu_canonical(src, 'e');
        r = link(real ? real : src, dst);
        free(real);
    } else {
        r = link(src, dst);
    }
    if (r < 0) {
        if (errno == EPERM)
            warnx("cannot create %s link '%s' to '%s': %s (not supported by this file system?)",
                  symbolic ? "symbolic" : "hard", dst, src, strerror(EPERM));
        else
            warn("cannot create link '%s' to '%s'", dst, src);
        return -1;
    }
    if (verbose)
        printf("'%s' -> '%s'\n", dst, src);
    return 0;
}

int main(int argc, char *argv[])
{
    struct stat st;
    const char *target;
    int c, status = 0, target_dir, nsrc;

    while ((c = getopt(argc, argv, "fLPsv")) != -1) {
        switch (c) {
        case 'f': force = 1; break;
        case 'L': follow = 1; break;
        case 'P': follow = 0; break;
        case 's': symbolic = 1; break;
        case 'v': verbose = 1; break;
        default: cu_usage(1, USAGE);
        }
    }
    if (optind >= argc)
        cu_usage(1, USAGE);
    if (argc - optind == 1) {
        target = ".";
        nsrc = 1;
    } else {
        target = argv[argc - 1];
        nsrc = argc - optind - 1;
    }
    target_dir = stat(target, &st) == 0 && S_ISDIR(st.st_mode);
    if (nsrc > 1 && !target_dir) {
        warnx("%s: Not a directory", target);
        return 1;
    }
    for (int i = optind; i < optind + nsrc; i++) {
        char *dst;
        if (target_dir) {
            char *base = cu_base(argv[i]);
            dst = cu_join(target, base);
            free(base);
        } else {
            dst = cu_xstrdup(target);
        }
        if (make_link(argv[i], dst) < 0)
            status = 1;
        free(dst);
    }
    return cu_finish(status);
}
