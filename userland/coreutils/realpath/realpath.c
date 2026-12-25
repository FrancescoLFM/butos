/*
 * realpath [-e|-m] [-qs] file...: print canonical absolute paths.
 * By default all but the last component must exist; -e requires all of
 * them, -m none. -s does not resolve symbolic links (only . and ..),
 * -q hides error messages.
 */

#include <err.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

/* Lexical normalization only (-s) */
static char *lexical(const char *path)
{
    char cwd[PATH_MAX];
    char *full, *out, *p;
    size_t len = 0;

    if (path[0] == '/')
        full = cu_xstrdup(path);
    else {
        if (getcwd(cwd, sizeof cwd) == NULL)
            return NULL;
        full = cu_join(cwd, path);
    }
    out = cu_xmalloc(strlen(full) + 2);
    out[0] = '/';
    out[1] = '\0';
    len = 1;
    for (p = strtok(full, "/"); p; p = strtok(NULL, "/")) {
        if (strcmp(p, ".") == 0)
            continue;
        if (strcmp(p, "..") == 0) {
            while (len > 1 && out[len - 1] != '/')
                len--;
            if (len > 1)
                len--;
            out[len] = '\0';
            continue;
        }
        if (len > 1)
            out[len++] = '/';
        strcpy(out + len, p);
        len += strlen(p);
    }
    free(full);
    return out;
}

int main(int argc, char *argv[])
{
    int c, mode = 'f', quiet = 0, no_links = 0, status = 0;

    while ((c = getopt(argc, argv, "emqs")) != -1) {
        switch (c) {
        case 'e': mode = 'e'; break;
        case 'm': mode = 'm'; break;
        case 'q': quiet = 1; break;
        case 's': no_links = 1; break;
        default: cu_usage(1, "realpath [-e|-m] [-qs] file...");
        }
    }
    if (optind >= argc)
        cu_usage(1, "realpath [-e|-m] [-qs] file...");
    for (int i = optind; i < argc; i++) {
        char *r = no_links ? lexical(argv[i]) : cu_canonical(argv[i], mode);
        if (r == NULL) {
            if (!quiet)
                warn("%s", argv[i]);
            status = 1;
            continue;
        }
        puts(r);
        free(r);
    }
    return cu_finish(status);
}
