/*
 * rmdir [-pv] dir...: remove empty directories. -p also removes each
 * parent directory named in the operand (a/b/c: a/b/c, a/b, a).
 */

#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

int main(int argc, char *argv[])
{
    int c, parents = 0, verbose = 0, status = 0;

    while ((c = getopt(argc, argv, "pv")) != -1) {
        if (c == 'p')
            parents = 1;
        else if (c == 'v')
            verbose = 1;
        else
            cu_usage(1, "rmdir [-pv] dir...");
    }
    if (optind >= argc)
        cu_usage(1, "rmdir [-pv] dir...");

    for (int i = optind; i < argc; i++) {
        char *path = cu_xstrdup(argv[i]);
        for (;;) {
            size_t n = strlen(path);
            char *slash;

            while (n > 1 && path[n - 1] == '/')
                path[--n] = '\0';
            if (rmdir(path) < 0) {
                warn("%s", path);
                status = 1;
                break;
            }
            if (verbose)
                printf("rmdir: removing directory, '%s'\n", path);
            if (!parents)
                break;
            slash = strrchr(path, '/');
            if (slash == NULL)
                break;
            while (slash > path && slash[-1] == '/')
                slash--;
            if (slash == path)
                break;
            *slash = '\0';
        }
        free(path);
    }
    return cu_finish(status);
}
