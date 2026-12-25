/*
 * chmod [-Rfv] mode file...: change file modes. mode is octal (755) or
 * symbolic: [ugoa]*[+-=][rwxXst]* or a permission copy (g=u), clauses
 * separated by commas. -R recurses into directories, -f suppresses most
 * messages, -v reports each file.
 */

#include <dirent.h>
#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cu.h"

#define USAGE "chmod [-Rfv] mode file..."

static int recursive, quiet, verbose;
static const char *spec;

static int change(const char *path)
{
    struct stat st;
    mode_t mode;
    int ret = 0;

    if (stat(path, &st) < 0) {
        if (!quiet)
            warn("%s", path);
        return -1;
    }
    if (cu_parse_mode(spec, st.st_mode, S_ISDIR(st.st_mode), &mode) < 0)
        errx(1, "invalid mode: '%s'", spec);
    if (chmod(path, mode & 07777) < 0) {
        if (!quiet)
            warn("%s", path);
        ret = -1;
    } else if (verbose) {
        printf("mode of '%s' changed to %04o\n", path, (unsigned) (mode & 07777));
    }
    if (recursive && S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        struct dirent *e;
        if (d == NULL) {
            if (!quiet)
                warn("%s", path);
            return -1;
        }
        while ((e = readdir(d)) != NULL) {
            char *child;
            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
                continue;
            child = cu_join(path, e->d_name);
            if (change(child) < 0)
                ret = -1;
            free(child);
        }
        closedir(d);
    }
    return ret;
}

int main(int argc, char *argv[])
{
    int i = 1, status = 0;
    mode_t dummy;

    /* Options by hand: "-w" or "-x" are modes, not options */
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--") == 0) {
            i++;
            break;
        }
        if (strspn(a + 1, "Rfv") != strlen(a + 1))
            break;
        for (a++; *a; a++) {
            if (*a == 'R')
                recursive = 1;
            else if (*a == 'f')
                quiet = 1;
            else
                verbose = 1;
        }
    }
    if (argc - i < 2) {
        if (argc - i == 1)
            warnx("missing operand after '%s'", argv[i]);
        cu_usage(1, USAGE);
    }
    spec = argv[i++];
    if (cu_parse_mode(spec, 0, 0, &dummy) < 0)
        errx(1, "invalid mode: '%s'", spec);
    for (; i < argc; i++)
        if (change(argv[i]) < 0)
            status = 1;
    return cu_finish(status);
}
