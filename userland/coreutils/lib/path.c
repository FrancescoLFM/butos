/* Path helpers */

#include <err.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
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

/* Appends component (len n) to the absolute path buf of length *len */
static int push(char *buf, size_t *len, const char *comp, size_t n)
{
    if (n == 1 && comp[0] == '.')
        return 0;
    if (n == 2 && comp[0] == '.' && comp[1] == '.') {
        while (*len > 1 && buf[*len - 1] != '/')
            (*len)--;
        if (*len > 1)
            (*len)--;
        buf[*len] = '\0';
        return 0;
    }
    if (*len + n + 2 > PATH_MAX) {
        errno = ENAMETOOLONG;
        return -1;
    }
    if (*len > 1)
        buf[(*len)++] = '/';
    memcpy(buf + *len, comp, n);
    *len += n;
    buf[*len] = '\0';
    return 0;
}

char *cu_canonical(const char *path, int mode)
{
    char buf[PATH_MAX], rest[PATH_MAX * 2], link[PATH_MAX];
    size_t len, links = 0;
    char *p;

    if (*path == '\0') {
        errno = ENOENT;
        return NULL;
    }
    if (path[0] == '/') {
        strcpy(buf, "/");
    } else if (getcwd(buf, sizeof buf) == NULL) {
        return NULL;
    }
    len = strlen(buf);
    if (strlen(path) >= sizeof rest) {
        errno = ENAMETOOLONG;
        return NULL;
    }
    strcpy(rest, path);
    p = rest;
    while (*p) {
        char *end;
        size_t n, saved;
        struct stat st;
        int last;

        while (*p == '/')
            p++;
        if (*p == '\0')
            break;
        end = p + strcspn(p, "/");
        n = (size_t) (end - p);
        last = end[strspn(end, "/")] == '\0';
        saved = len;
        if (push(buf, &len, p, n) < 0)
            return NULL;
        p = end;
        if (n <= 2 && p[-1] == '.' && (n == 1 || p[-2] == '.'))
            continue;
        if (lstat(buf, &st) < 0) {
            if (errno != ENOENT || mode == 'e' || (mode == 'f' && !last))
                return NULL;
            continue;
        }
        if (S_ISLNK(st.st_mode)) {
            ssize_t k = readlink(buf, link, sizeof link - 1);
            if (k < 0)
                return NULL;
            if (++links > 40) {
                errno = ELOOP;
                return NULL;
            }
            link[k] = '\0';
            if (k + strlen(p) + 1 >= sizeof rest) {
                errno = ENAMETOOLONG;
                return NULL;
            }
            /* Replace the component by the link target and go on */
            memmove(rest + k, p, strlen(p) + 1);
            memcpy(rest, link, (size_t) k);
            p = rest;
            if (link[0] == '/') {
                strcpy(buf, "/");
                len = 1;
            } else {
                len = saved;
                buf[len] = '\0';
            }
        } else if (!S_ISDIR(st.st_mode) && !last) {
            errno = ENOTDIR;
            return NULL;
        }
    }
    return cu_xstrdup(buf);
}
