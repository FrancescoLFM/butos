/*
 * rm [-dfiRrv] file...: remove files. -r/-R removes directories and their
 * contents, -d removes empty directories, -f ignores missing files and
 * never asks, -i asks before each removal, -v prints what is removed.
 * Operands whose last component is . or .. are refused, and so is /.
 */

#include <err.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

#define USAGE "rm [-dfiRrv] file..."

int main(int argc, char *argv[])
{
    struct cu_rm_opts o = { 0 };
    int c, status = 0;

    while ((c = getopt(argc, argv, "dfiRrv")) != -1) {
        switch (c) {
        case 'd': o.dir = 1; break;
        case 'f': o.force = 1; o.interactive = 0; break;
        case 'i': o.interactive = 1; o.force = 0; break;
        case 'R': case 'r': o.recursive = 1; break;
        case 'v': o.verbose = 1; break;
        default: cu_usage(1, USAGE);
        }
    }
    if (optind >= argc) {
        if (o.force)
            return 0;
        cu_usage(1, USAGE);
    }
    for (int i = optind; i < argc; i++) {
        char *base = cu_base(argv[i]);
        if (strcmp(base, ".") == 0 || strcmp(base, "..") == 0) {
            warnx("refusing to remove '.' or '..' directory: skipping '%s'", argv[i]);
            status = 1;
        } else if (strcmp(base, "/") == 0) {
            warnx("refusing to remove '/'");
            status = 1;
        } else if (cu_remove(argv[i], &o) < 0) {
            status = 1;
        }
        free(base);
    }
    return cu_finish(status);
}
