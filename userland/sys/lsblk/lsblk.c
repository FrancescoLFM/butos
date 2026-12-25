/*
 * lsblk - list block devices
 *
 *   lsblk [-b] [-f] [-n] [device...]
 *
 * Devices from /proc/partitions ("major minor #blocks name"): a disk is a
 * name without a trailing digit, its partitions follow as a tree. Mount
 * points and file system types from /proc/mounts, usage from statvfs.
 */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>

#include "sysutil.h"

struct dev {
    unsigned major, minor;
    unsigned long long kb;
    char name[32];
    char mount[256], fstype[32];
    int part;
};

static int bytes, fsinfo, noheadings;

static void usage(void)
{
    fprintf(stderr, "Usage: lsblk [-b] [-f] [-n] [device...]\n"
                    "  -b  sizes in bytes   -f  file system info   -n  no header\n");
    exit(2);
}

static void size_str(unsigned long long kb, char *buf, size_t n)
{
    if (bytes)
        snprintf(buf, n, "%llu", kb * 1024);
    else
        human_size(kb * 1024, buf, n);
}

static int wanted(const struct dev *d, int argc, char **argv)
{
    if (argc == 0)
        return 1;
    for (int i = 0; i < argc; i++) {
        const char *a = strncmp(argv[i], "/dev/", 5) == 0 ? argv[i] + 5 : argv[i];

        if (strcmp(a, d->name) == 0 || (d->part && strncmp(a, d->name, strlen(a)) == 0))
            return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    char *text, *line, *save = NULL;
    struct dev *devs = NULL;
    int n = 0, i;

    for (i = 1; i < argc && argv[i][0] == '-'; i++)
        for (const char *a = argv[i] + 1; *a; a++)
            switch (*a) {
            case 'b': bytes = 1; break;
            case 'f': fsinfo = 1; break;
            case 'n': noheadings = 1; break;
            case 'a': case 'l': break;
            default: usage();
            }
    text = read_file("/proc/partitions", NULL);
    if (text == NULL) {
        fprintf(stderr, "lsblk: /proc/partitions: %s\n", strerror(errno));
        return 1;
    }
    for (line = strtok_r(text, "\n", &save); line != NULL; line = strtok_r(NULL, "\n", &save)) {
        struct dev d;
        size_t l;

        memset(&d, 0, sizeof(d));
        if (sscanf(line, "%u %u %llu %31s", &d.major, &d.minor, &d.kb, d.name) != 4)
            continue;
        l = strlen(d.name);
        d.part = l > 0 && isdigit((unsigned char) d.name[l - 1]);
        devs = realloc(devs, sizeof(*devs) * (size_t) (n + 1));
        devs[n++] = d;
    }
    free(text);

    if ((text = read_file("/proc/mounts", NULL)) != NULL) {
        save = NULL;
        for (line = strtok_r(text, "\n", &save); line != NULL; line = strtok_r(NULL, "\n", &save)) {
            char src[128], dir[256], type[32];
            const char *base;

            if (sscanf(line, "%127s %255s %31s", src, dir, type) != 3)
                continue;
            base = strncmp(src, "/dev/", 5) == 0 ? src + 5 : src;
            for (int k = 0; k < n; k++)
                if (strcmp(devs[k].name, base) == 0 && devs[k].mount[0] == '\0') {
                    snprintf(devs[k].mount, sizeof(devs[k].mount), "%s", dir);
                    snprintf(devs[k].fstype, sizeof(devs[k].fstype), "%s", type);
                }
        }
        free(text);
    }

    if (!noheadings) {
        if (fsinfo)
            printf("%-10s %-7s %6s %6s %4s %s\n", "NAME", "FSTYPE", "SIZE", "AVAIL", "USE%", "MOUNTPOINT");
        else
            printf("%-10s %7s %8s %4s %-7s %s\n", "NAME", "MAJ:MIN", "SIZE", "TYPE", "FSTYPE", "MOUNTPOINT");
    }
    for (int k = 0; k < n; k++) {
        struct dev *d = &devs[k];
        char name[48], size[24], mm[16];
        int last = 1;

        if (!wanted(d, argc - i, argv + i))
            continue;
        if (d->part) {
            /* last partition of its disk? */
            last = k + 1 >= n || !devs[k + 1].part;
            snprintf(name, sizeof(name), "%s%s", last ? "`-" : "|-", d->name);
        } else {
            snprintf(name, sizeof(name), "%s", d->name);
        }
        size_str(d->kb, size, sizeof(size));
        if (fsinfo) {
            char avail[24] = "", use[8] = "";
            struct statvfs st;

            if (d->mount[0] && statvfs(d->mount, &st) == 0 && st.f_blocks > 0) {
                unsigned long long bs = st.f_frsize ? st.f_frsize : st.f_bsize;
                unsigned long long tot = (unsigned long long) st.f_blocks * bs;
                unsigned long long used = tot - (unsigned long long) st.f_bfree * bs;

                size_str((unsigned long long) st.f_bavail * bs / 1024, avail, sizeof(avail));
                snprintf(use, sizeof(use), "%llu%%", used * 100 / tot);
            }
            printf("%-10s %-7s %6s %6s %4s %s\n", name, d->fstype, size, avail, use, d->mount);
        } else {
            snprintf(mm, sizeof(mm), "%u:%u", d->major, d->minor);
            printf("%-10s %7s %8s %4s %-7s %s\n", name, mm, size, d->part ? "part" : "disk",
                   d->fstype, d->mount);
        }
    }
    free(devs);
    return 0;
}
