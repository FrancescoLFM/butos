/* Directory streams on top of SYS_getdents */

#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

#define DIRBUF 4096

struct __butos_dir {
    int fd;
    size_t pos, len;
    off_t tell;         /* position of the next entry to return */
    struct dirent ent;
    char buf[DIRBUF] __attribute__((aligned(8)));
};

DIR *fdopendir(int fd)
{
    struct stat st;
    DIR *d;

    if (fstat(fd, &st) < 0)
        return NULL;
    if (!S_ISDIR(st.st_mode)) {
        errno = ENOTDIR;
        return NULL;
    }
    d = calloc(1, sizeof *d);
    if (!d)
        return NULL;
    d->fd = fd;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    return d;
}

DIR *opendir(const char *path)
{
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR *d;

    if (fd < 0)
        return NULL;
    d = calloc(1, sizeof *d);
    if (!d) {
        close(fd);
        return NULL;
    }
    d->fd = fd;
    return d;
}

struct dirent *readdir(DIR *d)
{
    struct butos_dirent *be;
    size_t nlen;

    if (d->pos >= d->len) {
        ssize_t n = getdents(d->fd, d->buf, sizeof d->buf);
        if (n <= 0)
            return NULL;
        d->len = (size_t) n;
        d->pos = 0;
    }
    be = (struct butos_dirent *) (d->buf + d->pos);
    if (be->d_reclen == 0 || d->pos + be->d_reclen > d->len) {
        d->pos = d->len;
        errno = EIO;
        return NULL;
    }
    d->pos += be->d_reclen;
    d->ent.d_ino = be->d_ino;
    d->ent.d_off = be->d_off;
    d->ent.d_type = be->d_type;
    nlen = strnlen(be->d_name, sizeof d->ent.d_name - 1);
    memcpy(d->ent.d_name, be->d_name, nlen);
    d->ent.d_name[nlen] = 0;
    d->ent.d_reclen = (unsigned short) sizeof d->ent;
    d->tell = be->d_off;
    return &d->ent;
}

int readdir_r(DIR *restrict d, struct dirent *restrict ent, struct dirent **restrict res)
{
    int e = errno;
    struct dirent *r;

    errno = 0;
    r = readdir(d);
    if (!r && errno) {
        int err = errno;
        errno = e;
        *res = NULL;
        return err;
    }
    errno = e;
    if (r)
        memcpy(ent, r, sizeof *ent);
    *res = r ? ent : NULL;
    return 0;
}

int closedir(DIR *d)
{
    int r = close(d->fd);
    free(d);
    return r;
}

void rewinddir(DIR *d)
{
    lseek(d->fd, 0, SEEK_SET);
    d->pos = d->len = 0;
    d->tell = 0;
}

long telldir(DIR *d)
{
    return (long) d->tell;
}

void seekdir(DIR *d, long pos)
{
    if (lseek(d->fd, (off_t) pos, SEEK_SET) >= 0) {
        d->pos = d->len = 0;
        d->tell = pos;
    }
}

int dirfd(DIR *d)
{
    return d->fd;
}

int alphasort(const struct dirent **a, const struct dirent **b)
{
    return strcoll((*a)->d_name, (*b)->d_name);
}

/* Compares digit runs numerically: "file2" < "file10" */
int versionsort(const struct dirent **a, const struct dirent **b)
{
    const unsigned char *x = (const unsigned char *) (*a)->d_name;
    const unsigned char *y = (const unsigned char *) (*b)->d_name;

    while (*x && *y) {
        if (*x >= '0' && *x <= '9' && *y >= '0' && *y <= '9') {
            const unsigned char *xs = x, *ys = y;
            size_t lx, ly;
            int c;
            while (*xs == '0')
                xs++;
            while (*ys == '0')
                ys++;
            for (x = xs; *x >= '0' && *x <= '9'; x++)
                ;
            for (y = ys; *y >= '0' && *y <= '9'; y++)
                ;
            lx = (size_t) (x - xs);
            ly = (size_t) (y - ys);
            if (lx != ly)
                return lx < ly ? -1 : 1;
            c = memcmp(xs, ys, lx);
            if (c)
                return c;
            continue;
        }
        if (*x != *y)
            return *x - *y;
        x++;
        y++;
    }
    return *x - *y;
}

int scandir(const char *path, struct dirent ***res, int (*sel)(const struct dirent *),
            int (*cmp)(const struct dirent **, const struct dirent **))
{
    DIR *d = opendir(path);
    struct dirent *de, **list = NULL, **nl;
    size_t n = 0, cap = 0;
    int e;

    if (!d)
        return -1;
    errno = 0;
    while ((de = readdir(d))) {
        if (sel && !sel(de))
            continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 16;
            nl = realloc(list, cap * sizeof *list);
            if (!nl)
                goto fail;
            list = nl;
        }
        list[n] = malloc(sizeof *de);
        if (!list[n])
            goto fail;
        memcpy(list[n++], de, sizeof *de);
    }
    e = errno;
    closedir(d);
    if (e) {
        while (n)
            free(list[--n]);
        free(list);
        errno = e;
        return -1;
    }
    if (cmp && n > 1)
        qsort(list, n, sizeof *list, (int (*)(const void *, const void *)) cmp);
    *res = list;
    return (int) n;
fail:
    e = errno;
    while (n)
        free(list[--n]);
    free(list);
    closedir(d);
    errno = e ? e : ENOMEM;
    return -1;
}
