/*
 * chown [-Rhfv] owner[:group] file...
 * chgrp [-Rhfv] group file...        (built from this file with CHGRP)
 * Owners and groups are names (from /etc/passwd, /etc/group) or numbers;
 * "owner:" and ":group" change only one of the two. -R recurses, -h is
 * accepted (links are not followed anyway), -f is quiet, -v verbose.
 */

#include <dirent.h>
#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cu.h"

#ifdef CHGRP
#define USAGE "chgrp [-Rhfv] group file..."
#else
#define USAGE "chown [-Rhfv] owner[:group] file..."
#endif

static int recursive, quiet, verbose;
static uid_t uid = (uid_t) -1;
static gid_t gid = (gid_t) -1;

static int change(const char *path)
{
    struct stat st;
    int ret = 0;

    if (lstat(path, &st) < 0) {
        if (!quiet)
            warn("%s", path);
        return -1;
    }
    if (chown(path, uid, gid) < 0) {
        if (!quiet)
            warn("%s", path);
        ret = -1;
    } else if (verbose) {
        printf("ownership of '%s' retained or changed\n", path);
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
    int c, status = 0;
    char *spec;

    while ((c = getopt(argc, argv, "fHhLPRv")) != -1) {
        switch (c) {
        case 'f': quiet = 1; break;
        case 'R': recursive = 1; break;
        case 'v': verbose = 1; break;
        case 'H': case 'h': case 'L': case 'P': break;
        default: cu_usage(1, USAGE);
        }
    }
    if (argc - optind < 2)
        cu_usage(1, USAGE);
    spec = argv[optind++];
#ifdef CHGRP
    if (cu_parse_gid(spec, &gid) < 0)
        errx(1, "invalid group: '%s'", spec);
#else
    {
        char *colon = strchr(spec, ':');
        if (colon == NULL)
            colon = strchr(spec, '.');
        if (colon)
            *colon = '\0';
        if (*spec && cu_parse_uid(spec, &uid) < 0)
            errx(1, "invalid user: '%s'", spec);
        if (colon && colon[1] && cu_parse_gid(colon + 1, &gid) < 0)
            errx(1, "invalid group: '%s'", colon + 1);
    }
#endif
    for (int i = optind; i < argc; i++)
        if (change(argv[i]) < 0)
            status = 1;
    return cu_finish(status);
}
