/* directories: opendir/readdir/rewinddir/scandir, glob, nftw, long names */

#include <dirent.h>
#include <fcntl.h>
#include <ftw.h>
#include <glob.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/stat.h>
#include "t.h"

#define LONGNAME "a_rather_long_file_name.data"

static char dir[128];
static const char *const names[] = { "alpha.txt", "beta.txt", "sub", LONGNAME };
static int walked;

static int walk(const char *p, const struct stat *st, int type, struct FTW *f)
{
    (void) p;
    (void) st;
    (void) f;
    walked += type == FTW_F ? 1 : type == FTW_D || type == FTW_DP ? 100 : 10000;
    return 0;
}

static int only_txt(const struct dirent *d)
{
    size_t n = strlen(d->d_name);
    return n > 4 && !strcasecmp(d->d_name + n - 4, ".txt");
}

static int create(const char *name)
{
    char path[256];
    int fd;

    snprintf(path, sizeof path, "%s/%s", dir, name);
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return -1;
    write(fd, "x", 1);
    close(fd);
    return 0;
}

int main(void)
{
    DIR *d;
    struct dirent *e, **list;
    int i, n, seen, again, nnames = 3, files = 2;
    char path[256];
    glob_t g;
    long pos;

    snprintf(dir, sizeof dir, "%s/d%d", access("/tmp", W_OK) == 0 ? "/tmp" : ".", (int) getpid() % 100000);
    CHECK(mkdir(dir, 0755) == 0, "mkdir %s", dir);
    CHECK(create("alpha.txt") == 0 && create("beta.txt") == 0, "create files");
    snprintf(path, sizeof path, "%s/sub", dir);
    CHECK(mkdir(path, 0755) == 0, "mkdir sub");
    if (create(LONGNAME) == 0) {
        nnames = 4;
        files = 3;
    } else
        printf("dirent: long file names not supported (%s), skipped\n", strerror(errno));

    d = opendir(dir);
    CHECK(d != NULL, "opendir");
    if (!d)
        return t_done("dirent");
    seen = n = 0;
    pos = -1;
    while ((e = readdir(d))) {
        n++;
        for (i = 0; i < nnames; i++)
            if (!strcasecmp(e->d_name, names[i])) {
                seen |= 1 << i;
                if (i == 2)
                    CHECK(e->d_type == DT_DIR || e->d_type == DT_UNKNOWN, "d_type of sub %d", e->d_type);
                else
                    CHECK(e->d_type == DT_REG || e->d_type == DT_UNKNOWN, "d_type of %s", e->d_name);
                if (i == 0)
                    pos = telldir(d);
            }
    }
    CHECK(seen == (1 << nnames) - 1, "all entries seen (%#x)", seen);
    rewinddir(d);
    again = 0;
    while (readdir(d))
        again++;
    CHECK(again == n, "rewinddir: %d vs %d", again, n);
    if (pos >= 0) {
        seekdir(d, pos);
        CHECK(telldir(d) == pos, "seekdir/telldir");
    }
    CHECK(dirfd(d) >= 0, "dirfd");
    closedir(d);

    n = scandir(dir, &list, only_txt, alphasort);
    CHECK(n == 2 && !strcasecmp(list[0]->d_name, "alpha.txt") && !strcasecmp(list[1]->d_name, "beta.txt"),
          "scandir %d", n);
    for (i = 0; i < n; i++)
        free(list[i]);
    if (n >= 0)
        free(list);

    snprintf(path, sizeof path, "%s/*", dir);
    CHECK(glob(path, 0, NULL, &g) == 0 && (int) g.gl_pathc == nnames, "glob * (%d)", (int) g.gl_pathc);
    globfree(&g);
    snprintf(path, sizeof path, "%s/none*", dir);
    CHECK(glob(path, 0, NULL, &g) == GLOB_NOMATCH, "glob no match");

    CHECK(nftw(dir, walk, 8, FTW_PHYS) == 0 && walked == files + 200, "nftw counted %d", walked);

    snprintf(path, sizeof path, "%s/alpha.txt", dir);
    CHECK(opendir(path) == NULL && errno == ENOTDIR, "opendir on a file");
    CHECK(rmdir(dir) == -1 && errno == ENOTEMPTY, "rmdir non-empty");
    for (i = 0; i < nnames; i++) {
        if (i == 2)
            continue;
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        CHECK(unlink(path) == 0, "unlink %s", path);
    }
    snprintf(path, sizeof path, "%s/sub", dir);
    CHECK(rmdir(path) == 0 && rmdir(dir) == 0, "rmdir");
    return t_done("dirent");
}
