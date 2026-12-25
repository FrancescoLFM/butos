/* Shared main of md5sum and sha256sum: print or check (-c) digests */

#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "cu.h"

static int digest_fd(int fd, int algo, char *out)
{
    static char buf[32768];
    struct cu_hash h;
    ssize_t n;

    cu_hash_init(&h, algo);
    while ((n = read(fd, buf, sizeof buf)) > 0)
        cu_hash_update(&h, buf, (size_t) n);
    if (n < 0)
        return -1;
    cu_hash_final(&h, out);
    return 0;
}

static int digest_file(const char *path, int algo, char *out)
{
    int fd = cu_open_in(path), r;

    if (fd < 0)
        return -1;
    r = digest_fd(fd, algo, out);
    cu_close_in(fd);
    return r;
}

/* Checks the lines "digest  name" (or "digest *name") of a list */
static int check(const char *list, int algo, int quiet, int status_only)
{
    size_t hexlen = algo == CU_MD5 ? 32 : 64;
    FILE *f = strcmp(list, "-") == 0 ? stdin : fopen(list, "r");
    char *line = NULL, out[65];
    size_t cap = 0;
    ssize_t n;
    int bad = 0, unread = 0, lines = 0, malformed = 0;

    if (f == NULL) {
        warn("%s", list);
        return 1;
    }
    while ((n = getline(&line, &cap, f)) > 0) {
        char *name;
        if (line[n - 1] == '\n')
            line[--n] = '\0';
        if ((size_t) n < hexlen + 2 || strspn(line, "0123456789abcdefABCDEF") != hexlen ||
            line[hexlen] != ' ' || (line[hexlen + 1] != ' ' && line[hexlen + 1] != '*')) {
            malformed++;
            continue;
        }
        lines++;
        name = line + hexlen + 2;
        if (digest_file(name, algo, out) < 0) {
            if (!status_only)
                printf("%s: FAILED open or read\n", name);
            unread++;
            continue;
        }
        if (strncasecmp(out, line, hexlen) != 0) {
            bad++;
            if (!status_only)
                printf("%s: FAILED\n", name);
        } else if (!quiet && !status_only) {
            printf("%s: OK\n", name);
        }
    }
    free(line);
    if (f != stdin)
        fclose(f);
    if (lines == 0) {
        warnx("%s: no properly formatted checksum lines found", list);
        return 1;
    }
    if (!status_only) {
        if (malformed)
            warnx("WARNING: %d line%s improperly formatted", malformed, malformed > 1 ? "s are" : " is");
        if (unread)
            warnx("WARNING: %d listed file%s could not be read", unread, unread > 1 ? "s" : "");
        if (bad)
            warnx("WARNING: %d computed checksum%s did NOT match", bad, bad > 1 ? "s" : "");
    }
    return bad || unread ? 1 : 0;
}

int cu_sum_main(int argc, char *argv[], int algo)
{
    int check_mode = 0, quiet = 0, status_only = 0, status = 0, i;
    char out[65];

    for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        if (strcmp(argv[i], "--") == 0) {
            i++;
            break;
        } else if (strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "--check") == 0)
            check_mode = 1;
        else if (strcmp(argv[i], "--quiet") == 0)
            quiet = 1;
        else if (strcmp(argv[i], "--status") == 0)
            status_only = 1;
        else if (strcmp(argv[i], "-b") == 0 || strcmp(argv[i], "-t") == 0)
            ;
        else {
            warnx("invalid option '%s'", argv[i]);
            fprintf(stderr, "usage: %s [-c [--quiet|--status]] [file...]\n",
                    algo == CU_MD5 ? "md5sum" : "sha256sum");
            return 1;
        }
    }
    if (i >= argc)
        argv[--i] = "-";
    for (; i < argc; i++) {
        if (check_mode) {
            if (check(argv[i], algo, quiet, status_only))
                status = 1;
            continue;
        }
        if (digest_file(argv[i], algo, out) < 0) {
            warn("%s", argv[i]);
            status = 1;
            continue;
        }
        printf("%s  %s\n", out, argv[i]);
    }
    return cu_finish(status);
}
