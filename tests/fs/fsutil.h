/* Helpers shared by the filesystem tests (header only: every .c here is a test) */
#ifndef FSUTIL_H
#define FSUTIL_H

#include "rt.h"
#include <butos/mount.h>

/* Scratch directories: one on the ext2 root (outside /test, where every
   directory is a suite for the runner), one on FAT32, one on tmpfs */
#define ROOT_SCRATCH "/fstest"
#define FAT_SCRATCH "/fat/fstest"
#define TMP_SCRATCH "/tmp/scratch"

/* Calls fn(dir, name, type, ctx) for every entry but "." and "..": returns the count */
static __attribute__((unused)) long for_each_entry(const char *dir, void (*fn)(const char *, const char *, unsigned char, void *),
                           void *ctx)
{
    static char buf[2048];
    long fd = sc3(open, dir, O_RDONLY | O_DIRECTORY, 0), n, count = 0;

    if (fd < 0)
        return fd;
    while ((n = sc3(getdents, fd, buf, sizeof(buf))) > 0) {
        for (long off = 0; off < n;) {
            struct butos_dirent *d = (struct butos_dirent *) (buf + off);

            CHECK(d->d_reclen > 0 && d->d_reclen % 4 == 0);
            off += d->d_reclen;
            if (!strcmp(d->d_name, ".") || !strcmp(d->d_name, ".."))
                continue;
            count++;
            if (fn != NULL)
                fn(dir, d->d_name, d->d_type, ctx);
        }
    }
    sc1(close, fd);
    CHECK_EQ(n, 0);

    return count;
}

/* Whether dir lists exactly name (with this case) */
struct find_ctx {
    const char *name;
    int found;
};

static __attribute__((unused)) void find_fn(const char *dir, const char *name, unsigned char type, void *ctx)
{
    struct find_ctx *c = ctx;

    (void) dir;
    (void) type;
    if (!strcmp(name, c->name))
        c->found++;
}

static __attribute__((unused)) int dir_has(const char *dir, const char *name)
{
    struct find_ctx c = { name, 0 };

    for_each_entry(dir, find_fn, &c);
    return c.found;
}

/* First entry of dir other than "." and "..", 0 if there is one */
static __attribute__((unused)) int first_entry(const char *dir, char *name, size_t size)
{
    static char buf[1024];
    long fd = sc3(open, dir, O_RDONLY | O_DIRECTORY, 0), n;
    int found = 0;

    CHECK(fd >= 0);
    while (!found && (n = sc3(getdents, fd, buf, sizeof(buf))) > 0) {
        for (long off = 0; off < n;) {
            struct butos_dirent *d = (struct butos_dirent *) (buf + off);

            off += d->d_reclen;
            if (strcmp(d->d_name, ".") && strcmp(d->d_name, "..")) {
                rt_snprintf(name, size, "%s", d->d_name);
                found = 1;
                break;
            }
        }
    }
    sc1(close, fd);

    return found ? 0 : -1;
}

/* rm -rf */
static __attribute__((unused)) void rmtree(const char *path)
{
    struct stat st;
    char name[800], child[1100];

    if (sc2(lstat, path, &st) < 0)
        return;
    if ((st.st_mode & S_IFMT) != S_IFDIR) {
        CHECK_EQ(sc1(unlink, path), 0);
        return;
    }
    while (first_entry(path, name, sizeof(name)) == 0) {
        rt_snprintf(child, sizeof(child), "%s/%s", path, name);
        rmtree(child);
    }
    CHECK_EQ(sc1(rmdir, path), 0);
}

/* Fresh empty directory */
static __attribute__((unused)) void fresh_dir(const char *path)
{
    rmtree(path);
    CHECK_EQ(sc2(mkdir, path, 0755), 0);
}

static __attribute__((unused)) long file_size(const char *path)
{
    struct stat st;
    long r = sc2(stat, path, &st);

    return r < 0 ? r : (long) st.st_size;
}

static __attribute__((unused)) unsigned long free_bytes(const char *path)
{
    struct statvfs sv;

    CHECK_EQ(sc2(statvfs, path, &sv), 0);
    return (unsigned long) sv.f_bavail * sv.f_frsize;
}

#endif
