/*
 * mv [-finv] source target
 * mv [-finv] source... directory
 * rename(), falling back to copy and remove across file systems (EXDEV).
 * -f never ask, -i ask before overwriting, -n never overwrite, -v verbose.
 */

#include <err.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cu.h"

#define USAGE "mv [-finv] source target\n       mv [-finv] source... directory"

static int interactive, no_clobber, verbose;

static int move(const char *src, const char *dst)
{
    struct stat ss, ds;
    int dst_exists;

    if (lstat(src, &ss) < 0) {
        warn("%s", src);
        return -1;
    }
    dst_exists = lstat(dst, &ds) == 0;
    if (dst_exists) {
        if (cu_same_file(src, &ss, dst, &ds)) {
            warnx("'%s' and '%s' are the same file", src, dst);
            return -1;
        }
        if (no_clobber)
            return 0;
        if (interactive && !cu_confirm("overwrite '%s'? ", dst))
            return 0;
        if (S_ISDIR(ss.st_mode) && !S_ISDIR(ds.st_mode)) {
            warnx("cannot overwrite non-directory '%s' with directory '%s'", dst, src);
            return -1;
        }
        if (!S_ISDIR(ss.st_mode) && S_ISDIR(ds.st_mode)) {
            warnx("cannot overwrite directory '%s' with non-directory '%s'", dst, src);
            return -1;
        }
    }
    if (S_ISDIR(ss.st_mode)) {
        char *parent = cu_parent(dst);
        int inside = cu_is_inside(dst_exists ? dst : parent, src);
        free(parent);
        if (inside) {
            warnx("cannot move '%s' to a subdirectory of itself, '%s'", src, dst);
            return -1;
        }
    }

    if (rename(src, dst) == 0) {
        if (verbose)
            printf("renamed '%s' -> '%s'\n", src, dst);
        return 0;
    }
    if (errno != EXDEV) {
        warn("cannot move '%s' to '%s'", src, dst);
        return -1;
    }

    /* Another file system: copy everything, then remove the source */
    {
        struct cu_cp_opts co = { .recursive = 1, .preserve = 1, .force = 1, .deref = CU_DEREF_NONE };
        struct cu_rm_opts ro = { .recursive = 1, .force = 1 };

        if (dst_exists) {
            struct cu_rm_opts rd = { .recursive = 1, .force = 1 };
            if (S_ISDIR(ds.st_mode) ? rmdir(dst) < 0 : cu_remove(dst, &rd) < 0) {
                warn("%s", dst);
                return -1;
            }
        }
        if (cu_copy(src, dst, &co) < 0)
            return -1;
        if (cu_remove(src, &ro) < 0)
            return -1;
        if (verbose)
            printf("copied '%s' -> '%s', removed '%s'\n", src, dst, src);
    }
    return 0;
}

int main(int argc, char *argv[])
{
    struct stat st;
    const char *target;
    int c, status = 0, target_dir;

    while ((c = getopt(argc, argv, "finv")) != -1) {
        switch (c) {
        case 'f': interactive = 0; no_clobber = 0; break;
        case 'i': interactive = 1; no_clobber = 0; break;
        case 'n': no_clobber = 1; interactive = 0; break;
        case 'v': verbose = 1; break;
        default: cu_usage(1, USAGE);
        }
    }
    if (argc - optind < 2) {
        if (argc - optind == 1)
            warnx("missing destination file operand after '%s'", argv[optind]);
        cu_usage(1, USAGE);
    }
    target = argv[argc - 1];
    target_dir = stat(target, &st) == 0 && S_ISDIR(st.st_mode);
    if (argc - optind > 2 && !target_dir) {
        if (stat(target, &st) < 0)
            warn("%s", target);
        else
            warnx("%s: Not a directory", target);
        return 1;
    }

    for (int i = optind; i < argc - 1; i++) {
        char *dst;
        if (target_dir) {
            char *base = cu_base(argv[i]);
            dst = cu_join(target, base);
            free(base);
        } else {
            dst = cu_xstrdup(target);
        }
        if (move(argv[i], dst) < 0)
            status = 1;
        free(dst);
    }
    return cu_finish(status);
}
