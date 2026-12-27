/*
 * readlink [-fem] [-nqsv] file...: print the target of symbolic links.
 * -f canonicalizes (all but the last component must exist), -e (all
 * must exist), -m (none need to); -n omits the newline, -q/-s are quiet,
 * -v reports errors. Without -f/-e/-m a file that is not a link makes
 * readlink fail silently.
 */

#include <err.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "cu.h"

int main(int argc, char *argv[])
{
    int c, mode = 0, newline = 1, verbose = 0, status = 0;

    while ((c = getopt(argc, argv, "efmnqsv")) != -1) {
        switch (c) {
        case 'e': case 'f': case 'm': mode = c; break;
        case 'n': newline = 0; break;
        case 'q': case 's': verbose = 0; break;
        case 'v': verbose = 1; break;
        default: cu_usage(1, "readlink [-fem] [-nqsv] file...");
        }
    }
    if (optind >= argc)
        cu_usage(1, "readlink [-fem] [-nqsv] file...");
    if (argc - optind > 1)
        newline = 1;
    for (int i = optind; i < argc; i++) {
        if (mode) {
            char *r = cu_canonical(argv[i], mode);
            if (r == NULL) {
                if (verbose)
                    warn("%s", argv[i]);
                status = 1;
                continue;
            }
            fputs(r, stdout);
            free(r);
        } else {
            char buf[PATH_MAX];
            ssize_t n = readlink(argv[i], buf, sizeof buf - 1);
            if (n < 0) {
                if (verbose)
                    warn("%s", argv[i]);
                status = 1;
                continue;
            }
            fwrite(buf, 1, (size_t) n, stdout);
        }
        if (newline)
            putchar('\n');
    }
    return cu_finish(status);
}
