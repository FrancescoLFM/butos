/*
 * cp [-finpRrv] [-H|-L|-P] source target
 * cp [-finpRrv] [-H|-L|-P] source... directory
 * -R/-r copy directories recursively, -f remove a destination that can't
 * be opened, -i ask before overwriting, -n never overwrite, -p preserve
 * mode, owner and times, -v print each copy. Symbolic links are followed
 * unless -R is given; -L follows all, -H only operands, -P none.
 */

#include <err.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cu.h"

#define USAGE "cp [-finpRrv] source target\n       cp [-finpRrv] source... directory"

int main(int argc, char *argv[])
{
    struct cu_cp_opts o = { 0 };
    struct stat st;
    const char *target;
    int c, status = 0, target_dir, deref = -1;

    while ((c = getopt(argc, argv, "fiHLnPpRrv")) != -1) {
        switch (c) {
        case 'f': o.force = 1; o.interactive = 0; o.no_clobber = 0; break;
        case 'i': o.interactive = 1; o.no_clobber = 0; break;
        case 'n': o.no_clobber = 1; o.interactive = 0; break;
        case 'p': o.preserve = 1; break;
        case 'R': case 'r': o.recursive = 1; break;
        case 'v': o.verbose = 1; break;
        case 'H': deref = CU_DEREF_ARGS; break;
        case 'L': deref = CU_DEREF_ALL; break;
        case 'P': deref = CU_DEREF_NONE; break;
        default: cu_usage(1, USAGE);
        }
    }
    /* Links are followed unless copying recursively (then -H, -L, -P) */
    o.deref = deref >= 0 ? deref : o.recursive ? CU_DEREF_NONE : CU_DEREF_ALL;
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
        if (cu_copy(argv[i], dst, &o) < 0)
            status = 1;
        free(dst);
    }
    return cu_finish(status);
}
