/*
 * mkdir [-pv] [-m mode] dir...: create directories. -p creates missing
 * parents (and accepts existing directories), -m sets the mode (octal or
 * symbolic, relative to a=rwx), -v prints each created directory.
 */

#include <err.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cu.h"

static int verbose;

static int make_dir(const char *path, mode_t mode, int explicit_mode)
{
    if (mkdir(path, mode) < 0)
        return -1;
    /* mkdir() applies the umask: -m is absolute */
    if (explicit_mode && chmod(path, mode) < 0)
        return -1;
    if (verbose)
        printf("mkdir: created directory '%s'\n", path);
    return 0;
}

static int make_parents(char *path, mode_t mode, int explicit_mode)
{
    struct stat st;
    mode_t mask = umask(0);
    /* Intermediate directories: u+wx so the next level can be created */
    mode_t pmode = (S_IRWXU | S_IRWXG | S_IRWXO) & ~mask;
    char *p = path;

    umask(mask);
    pmode |= S_IWUSR | S_IXUSR;
    while (*p == '/')
        p++;
    for (;;) {
        char *slash = strchr(p, '/');
        int last;

        if (slash)
            *slash = '\0';
        last = slash == NULL || slash[1 + strspn(slash + 1, "/")] == '\0';
        if (stat(path, &st) == 0) {
            if (!S_ISDIR(st.st_mode)) {
                errno = ENOTDIR;
                warn("%s", path);
                return -1;
            }
        } else if ((last ? make_dir(path, mode, explicit_mode) : make_dir(path, pmode, 0)) < 0 &&
                   errno != EEXIST) {
            warn("%s", path);
            return -1;
        }
        if (slash == NULL || last)
            break;
        *slash = '/';
        p = slash + 1;
        while (*p == '/')
            p++;
    }
    return 0;
}

int main(int argc, char *argv[])
{
    int c, parents = 0, status = 0, explicit_mode = 0;
    mode_t mode = S_IRWXU | S_IRWXG | S_IRWXO;

    while ((c = getopt(argc, argv, "m:pv")) != -1) {
        switch (c) {
        case 'm':
            if (cu_parse_mode(optarg, S_IRWXU | S_IRWXG | S_IRWXO, 1, &mode) < 0)
                errx(1, "invalid mode '%s'", optarg);
            explicit_mode = 1;
            break;
        case 'p': parents = 1; break;
        case 'v': verbose = 1; break;
        default: cu_usage(1, "mkdir [-pv] [-m mode] dir...");
        }
    }
    if (optind >= argc)
        cu_usage(1, "mkdir [-pv] [-m mode] dir...");

    for (int i = optind; i < argc; i++) {
        if (parents) {
            char *path = cu_xstrdup(argv[i]);
            if (make_parents(path, mode, explicit_mode) < 0)
                status = 1;
            free(path);
        } else if (make_dir(argv[i], mode, explicit_mode) < 0) {
            warn("%s", argv[i]);
            status = 1;
        }
    }
    return cu_finish(status);
}
