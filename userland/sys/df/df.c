/*
 * df - report file system disk space usage
 *
 *   df [-k | -h | -P] [-T] [-a] [-t type] [file...]
 *
 * File systems come from /proc/mounts ("dev dir type opts 0 0"); without it
 * only "/" is shown. Sizes come from statvfs().
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>

#include "sysutil.h"

struct mnt {
    char dev[128], dir[256], type[32];
};

static int human, show_type, show_all, posix;
static const char *only_type;
static int status;

static void usage(void)
{
    fprintf(stderr, "Usage: df [-k|-h|-P] [-T] [-a] [-t type] [file...]\n");
    exit(2);
}

static int load_mounts(struct mnt **out)
{
    char *text = read_file("/proc/mounts", NULL), *line, *save = NULL;
    struct mnt *m = NULL;
    int n = 0;

    if (text == NULL) {
        m = calloc(1, sizeof(*m));
        strcpy(m->dev, "rootfs");
        strcpy(m->dir, "/");
        m->type[0] = '\0';
        *out = m;
        return 1;
    }
    for (line = strtok_r(text, "\n", &save); line != NULL; line = strtok_r(NULL, "\n", &save)) {
        struct mnt x;

        memset(&x, 0, sizeof(x));
        if (sscanf(line, "%127s %255s %31s", x.dev, x.dir, x.type) < 3)
            continue;
        m = realloc(m, sizeof(*m) * (size_t) (n + 1));
        m[n++] = x;
    }
    free(text);
    *out = m;
    return n;
}

static void header(void)
{
    printf("%-16s", "Filesystem");
    if (show_type)
        printf(" %-8s", "Type");
    if (human)
        printf(" %6s %6s %6s %5s %s\n", "Size", "Used", "Avail", "Use%", "Mounted on");
    else
        printf(" %10s %10s %10s %*s %s\n", posix ? "1024-blocks" : "1K-blocks", "Used", "Available",
               posix ? 8 : 5, posix ? "Capacity" : "Use%", "Mounted on");
}

static void show(const struct mnt *m, const char *path)
{
    struct statvfs st;
    unsigned long long bs, total, avail, used, pct;
    const char *type = m->type;

    if (statvfs(path, &st) < 0) {
        fprintf(stderr, "df: %s: %s\n", path, strerror(errno));
        status = 1;
        return;
    }
    if (type[0] == '\0')
        type = st.f_fstype;
    if (only_type != NULL && strcmp(only_type, type) != 0)
        return;
    bs = st.f_frsize ? st.f_frsize : st.f_bsize;
    total = (unsigned long long) st.f_blocks * bs;
    avail = (unsigned long long) st.f_bavail * bs;
    used = total - (unsigned long long) st.f_bfree * bs;
    if (!show_all && total == 0)
        return;
    pct = used + avail ? (used * 100 + used + avail - 1) / (used + avail) : 0;
    printf("%-16s", m->dev);
    if (show_type)
        printf(" %-8s", type);
    if (human) {
        char a[16], b[16], c[16];

        printf(" %6s %6s %6s", human_size(total, a, sizeof(a)), human_size(used, b, sizeof(b)),
               human_size(avail, c, sizeof(c)));
        if (total)
            printf(" %4llu%%", pct);
        else
            printf(" %5s", "-");
    } else {
        printf(" %10llu %10llu %10llu", total / 1024, used / 1024, avail / 1024);
        if (total)
            printf(" %*llu%%", posix ? 7 : 4, pct);
        else
            printf(" %*s", posix ? 8 : 5, "-");
    }
    printf(" %s\n", m->dir);
}

/* Longest mount point that is a prefix of path */
static const struct mnt *mount_of(const struct mnt *m, int n, const char *path)
{
    const struct mnt *best = NULL;
    size_t bl = 0;

    for (int i = 0; i < n; i++) {
        size_t l = strlen(m[i].dir);

        if (strncmp(path, m[i].dir, l) == 0 && (path[l] == '/' || path[l] == '\0' || l == 1) && l >= bl) {
            best = &m[i];
            bl = l;
        }
    }
    return best;
}

int main(int argc, char **argv)
{
    struct mnt *m;
    int n, i;

    for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        const char *a = argv[i];

        if (strcmp(a, "--") == 0) {
            i++;
            break;
        }
        if (strcmp(a, "--human-readable") == 0) {
            human = 1;
            continue;
        }
        for (a++; *a; a++)
            switch (*a) {
            case 'k': human = 0; break;
            case 'h': human = 1; break;
            case 'P': posix = 1; break;
            case 'T': show_type = 1; break;
            case 'a': show_all = 1; break;
            case 't':
                if (a[1])
                    only_type = a + 1;
                else if (i + 1 < argc)
                    only_type = argv[++i];
                else
                    usage();
                a += strlen(a) - 1;
                break;
            default: usage();
            }
    }
    n = load_mounts(&m);
    header();
    if (i == argc) {
        for (int k = 0; k < n; k++)
            show(&m[k], m[k].dir);
    } else {
        for (; i < argc; i++) {
            char real[1024];
            const struct mnt *mm;
            struct mnt tmp;

            if (realpath(argv[i], real) == NULL) {
                fprintf(stderr, "df: %s: %s\n", argv[i], strerror(errno));
                status = 1;
                continue;
            }
            mm = mount_of(m, n, real);
            if (mm == NULL) {
                memset(&tmp, 0, sizeof(tmp));
                strcpy(tmp.dev, "-");
                snprintf(tmp.dir, sizeof(tmp.dir), "%s", real);
                mm = &tmp;
            }
            show(mm, real);
        }
    }
    free(m);
    return status;
}
