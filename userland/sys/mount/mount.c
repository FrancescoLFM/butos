/*
 * mount - mount a file system
 *
 *   mount                                  list mounted file systems
 *   mount [-t type] [-o opts] [-r] source dir
 *   mount -a [-t type]                     mount what /etc/fstab lists
 *
 * Known types: ext2 and vfat (block devices like /dev/hda3), tmpfs, procfs/proc,
 * devfs. Option ro (or -r) sets MS_RDONLY; the remaining options are passed
 * to the file system as data (e.g. tmpfs size=1M).
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>

#include "sysutil.h"

static void usage(void)
{
    fprintf(stderr, "Usage: mount\n"
                    "       mount [-t type] [-o options] [-r] source directory\n"
                    "       mount -a [-t type]\n");
    exit(2);
}

static int list(const char *only)
{
    char *text = read_file("/proc/mounts", NULL), *line, *save = NULL;

    if (text == NULL) {
        fprintf(stderr, "mount: /proc/mounts: %s\n", strerror(errno));
        return 1;
    }
    for (line = strtok_r(text, "\n", &save); line != NULL; line = strtok_r(NULL, "\n", &save)) {
        char dev[128], dir[256], type[32], opts[128];

        if (sscanf(line, "%127s %255s %31s %127s", dev, dir, type, opts) < 4)
            continue;
        if (only != NULL && strcmp(only, type) != 0)
            continue;
        printf("%s on %s type %s (%s)\n", dev, dir, type, opts);
    }
    free(text);
    return 0;
}

/* Splits "ro,size=1M" into flags and the file system data */
static unsigned long parse_opts(const char *opts, char *data, size_t n)
{
    char *copy = strdup(opts), *tok, *save = NULL;
    unsigned long flags = 0;

    data[0] = '\0';
    for (tok = strtok_r(copy, ",", &save); tok != NULL; tok = strtok_r(NULL, ",", &save)) {
        if (strcmp(tok, "ro") == 0)
            flags |= MS_RDONLY;
        else if (strcmp(tok, "rw") == 0)
            flags &= ~(unsigned long) MS_RDONLY;
        else if (strcmp(tok, "defaults") == 0 || strcmp(tok, "auto") == 0 || strcmp(tok, "noauto") == 0)
            continue;
        else {
            if (data[0] != '\0')
                strncat(data, ",", n - strlen(data) - 1);
            strncat(data, tok, n - strlen(data) - 1);
        }
    }
    free(copy);
    return flags;
}

static int is_mounted(const char *dir)
{
    char *text = read_file("/proc/mounts", NULL), *line, *save = NULL;
    int found = 0;

    if (text == NULL)
        return 0;
    for (line = strtok_r(text, "\n", &save); line != NULL && !found; line = strtok_r(NULL, "\n", &save)) {
        char dev[128], d[256];

        if (sscanf(line, "%127s %255s", dev, d) == 2 && strcmp(d, dir) == 0)
            found = 1;
    }
    free(text);
    return found;
}

static int do_mount(const char *src, const char *dir, const char *type, const char *opts, int verbose)
{
    char data[256];
    unsigned long flags = parse_opts(opts ? opts : "", data, sizeof(data));

    if (type == NULL)
        type = strncmp(src, "/dev/", 5) == 0 ? "vfat" : src;
    if (mount(src, dir, type, flags, data[0] ? data : NULL) < 0) {
        fprintf(stderr, "mount: %s on %s: %s\n", src, dir, strerror(errno));
        return 1;
    }
    if (verbose)
        printf("mount: %s mounted on %s\n", src, dir);
    return 0;
}

static int mount_all(const char *only)
{
    FILE *f = fopen("/etc/fstab", "r");
    char line[512];
    int ret = 0;

    if (f == NULL) {
        fprintf(stderr, "mount: /etc/fstab: %s\n", strerror(errno));
        return 1;
    }
    while (fgets(line, sizeof(line), f) != NULL) {
        char src[128], dir[256], type[32], opts[128] = "defaults";

        if (line[0] == '#' || sscanf(line, "%127s %255s %31s %127s", src, dir, type, opts) < 3)
            continue;
        if (strstr(opts, "noauto") != NULL || (only != NULL && strcmp(type, only) != 0))
            continue;
        if (strcmp(dir, "/") == 0 || strcmp(type, "swap") == 0 || is_mounted(dir))
            continue;
        ret |= do_mount(src, dir, type, opts, 0);
    }
    fclose(f);
    return ret;
}

int main(int argc, char **argv)
{
    const char *type = NULL;
    char opts[256] = "";
    int all = 0, verbose = 0, i;

    for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        const char *a = argv[i];

        for (a++; *a; a++)
            switch (*a) {
            case 'a': all = 1; break;
            case 'r': strncat(opts, opts[0] ? ",ro" : "ro", sizeof(opts) - strlen(opts) - 1); break;
            case 'w': strncat(opts, opts[0] ? ",rw" : "rw", sizeof(opts) - strlen(opts) - 1); break;
            case 'v': verbose = 1; break;
            case 'n': case 'f': break;
            case 't': case 'o': {
                const char *arg = a[1] ? a + 1 : (i + 1 < argc ? argv[++i] : NULL);

                if (arg == NULL)
                    usage();
                if (*a == 't')
                    type = arg;
                else {
                    if (opts[0])
                        strncat(opts, ",", sizeof(opts) - strlen(opts) - 1);
                    strncat(opts, arg, sizeof(opts) - strlen(opts) - 1);
                }
                a += strlen(a) - 1;
                break;
            }
            default: usage();
            }
    }
    if (type != NULL && strcmp(type, "proc") == 0)
        type = "procfs";
    if (all)
        return mount_all(type);
    if (i == argc)
        return list(type);
    if (argc - i != 2)
        usage();
    return do_mount(argv[i], argv[i + 1], type, opts, verbose);
}
