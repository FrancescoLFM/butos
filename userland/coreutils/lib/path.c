/* Path helpers */

#include <err.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include "cu.h"

void *cu_xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);

    if (p == NULL)
        err(1, NULL);
    return p;
}

char *cu_xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;

    return memcpy(cu_xmalloc(n), s, n);
}

char *cu_join(const char *dir, const char *name)
{
    size_t dl = strlen(dir), nl = strlen(name);
    char *p = cu_xmalloc(dl + nl + 2);

    memcpy(p, dir, dl);
    if (dl == 0 || dir[dl - 1] != '/')
        p[dl++] = '/';
    memcpy(p + dl, name, nl + 1);
    return p;
}

char *cu_base(const char *path)
{
    size_t end = strlen(path), start;
    char *p;

    while (end > 1 && path[end - 1] == '/')
        end--;
    start = end;
    while (start > 0 && path[start - 1] != '/')
        start--;
    if (end == start && end > 0)    /* "/" or "///" */
        return cu_xstrdup("/");
    p = cu_xmalloc(end - start + 1);
    memcpy(p, path + start, end - start);
    p[end - start] = '\0';
    return p;
}

char *cu_parent(const char *path)
{
    size_t n = strlen(path);
    char *p;

    while (n > 1 && path[n - 1] == '/')
        n--;
    while (n > 0 && path[n - 1] != '/')
        n--;
    if (n == 0)
        return cu_xstrdup(".");
    while (n > 1 && path[n - 1] == '/')
        n--;
    p = cu_xmalloc(n + 1);
    memcpy(p, path, n);
    p[n] = '\0';
    return p;
}

int cu_same_file(const char *a, const struct stat *sa, const char *b, const struct stat *sb)
{
    char ra[PATH_MAX], rb[PATH_MAX];

    if (sa->st_dev != sb->st_dev || sa->st_ino != sb->st_ino)
        return 0;
    /* FAT gives inode 0 to every empty file: compare the names too */
    if (sa->st_ino != 0)
        return 1;
    if (realpath(a, ra) == NULL || realpath(b, rb) == NULL)
        return 0;
    return strcmp(ra, rb) == 0;
}

int cu_is_inside(const char *path, const char *dir)
{
    char rp[PATH_MAX], rd[PATH_MAX];
    size_t n;

    if (realpath(path, rp) == NULL || realpath(dir, rd) == NULL)
        return 0;
    n = strlen(rd);
    if (strcmp(rd, "/") == 0)
        return 1;
    return strncmp(rp, rd, n) == 0 && (rp[n] == '\0' || rp[n] == '/');
}
