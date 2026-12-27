/*
 * du - estimate file space usage
 *
 *   du [-a | -s] [-c] [-h | -k] [-d depth] [-x] [file...]
 *
 * Sizes are in 1024-byte units (st_blocks, or the size rounded up when the
 * file system reports no blocks).
 */
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "sysutil.h"

static int all, summarize, human, total, one_fs;
static long max_depth = -1;
static int status;

static void usage(void)
{
    fprintf(stderr, "Usage: du [-a|-s] [-c] [-h|-k] [-d depth] [-x] [file...]\n");
    exit(2);
}

static unsigned long long usage_of(const struct stat *st)
{
    if (st->st_blocks > 0)
        return (unsigned long long) st->st_blocks * 512;
    return ((unsigned long long) st->st_size + 511) / 512 * 512;
}

static void report(unsigned long long bytes, const char *path)
{
    char buf[32];

    if (human)
        printf("%s\t%s\n", human_size(bytes, buf, sizeof(buf)), path);
    else
        printf("%llu\t%s\n", (bytes + 1023) / 1024, path);
}

static unsigned long long walk(const char *path, int depth, dev_t dev)
{
    struct stat st;
    unsigned long long sum;
    DIR *d;
    struct dirent *de;

    if (lstat(path, &st) < 0) {
        fprintf(stderr, "du: cannot access '%s': %s\n", path, strerror(errno));
        status = 1;
        return 0;
    }
    sum = usage_of(&st);
    if (S_ISDIR(st.st_mode) && !(one_fs && depth > 0 && st.st_dev != dev)) {
        d = opendir(path);
        if (d == NULL) {
            fprintf(stderr, "du: cannot read directory '%s': %s\n", path, strerror(errno));
            status = 1;
        } else {
            while ((de = readdir(d)) != NULL) {
                size_t len;
                char *child;

                if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
                    continue;
                len = strlen(path) + strlen(de->d_name) + 2;
                child = malloc(len);
                if (child == NULL)
                    continue;
                if (path[strlen(path) - 1] == '/')
                    snprintf(child, len, "%s%s", path, de->d_name);
                else
                    snprintf(child, len, "%s/%s", path, de->d_name);
                sum += walk(child, depth + 1, depth == 0 ? st.st_dev : dev);
                free(child);
            }
            closedir(d);
        }
    }
    {
        int show;

        if (summarize)
            show = depth == 0;
        else if (S_ISDIR(st.st_mode))
            show = max_depth < 0 || depth <= max_depth;
        else
            show = depth == 0 || (all && (max_depth < 0 || depth <= max_depth));
        if (show)
            report(sum, path);
    }
    return sum;
}

int main(int argc, char **argv)
{
    unsigned long long grand = 0;
    int i;

    for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        const char *a = argv[i];

        if (strcmp(a, "--") == 0) {
            i++;
            break;
        }
        for (a++; *a; a++)
            switch (*a) {
            case 'a': all = 1; break;
            case 's': summarize = 1; break;
            case 'c': total = 1; break;
            case 'h': human = 1; break;
            case 'k': human = 0; break;
            case 'x': one_fs = 1; break;
            case 'H': case 'L': case 'P': break;
            case 'd':
                if (a[1])
                    max_depth = strtol(a + 1, NULL, 10);
                else if (i + 1 < argc)
                    max_depth = strtol(argv[++i], NULL, 10);
                else
                    usage();
                a += strlen(a) - 1;
                break;
            default: usage();
            }
    }
    if (all && summarize) {
        fprintf(stderr, "du: cannot both summarize and show all entries\n");
        return 2;
    }
    if (i == argc)
        grand += walk(".", 0, 0);
    for (; i < argc; i++)
        grand += walk(argv[i], 0, 0);
    if (total)
        report(grand, "total");
    return status;
}
