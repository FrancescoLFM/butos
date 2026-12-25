/* Recursive remove (rm, mv) and copy (cp, mv) */

#include <dirent.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <utime.h>
#include "cu.h"

static int cmp_names(const void *a, const void *b)
{
    return strcmp(*(char *const *) a, *(char *const *) b);
}

/* Names in dir except . and .., sorted; NULL terminated (malloc'd).
   The directory is read completely and closed before the caller changes it. */
static char **list_dir(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char **v;
    size_t n = 0, cap = 16;

    if (d == NULL)
        return NULL;
    v = cu_xmalloc(cap * sizeof *v);
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
            continue;
        if (n + 1 >= cap) {
            cap *= 2;
            v = realloc(v, cap * sizeof *v);
            if (v == NULL)
                err(1, NULL);
        }
        v[n++] = cu_xstrdup(e->d_name);
    }
    closedir(d);
    qsort(v, n, sizeof *v, cmp_names);
    v[n] = NULL;
    return v;
}

static void free_list(char **v)
{
    for (char **p = v; *p; p++)
        free(*p);
    free(v);
}

int cu_remove(const char *path, const struct cu_rm_opts *o)
{
    struct stat st;
    int ret = 0;

    if (lstat(path, &st) < 0) {
        if (o->force && errno == ENOENT)
            return 0;
        warn("%s", path);
        return -1;
    }

    if (S_ISDIR(st.st_mode)) {
        char **names;

        if (!o->recursive) {
            if (!o->dir) {
                errno = EISDIR;
                warn("%s", path);
                return -1;
            }
            if (o->interactive && !cu_confirm("remove directory '%s'? ", path))
                return 0;
            if (rmdir(path) < 0) {
                warn("%s", path);
                return -1;
            }
            if (o->verbose)
                printf("removed directory '%s'\n", path);
            return 0;
        }
        if (o->interactive && !cu_confirm("descend into directory '%s'? ", path))
            return 0;
        names = list_dir(path);
        if (names == NULL) {
            warn("%s", path);
            return -1;
        }
        for (char **p = names; *p; p++) {
            char *child = cu_join(path, *p);
            if (cu_remove(child, o) < 0)
                ret = -1;
            free(child);
        }
        free_list(names);
        if (o->interactive && !cu_confirm("remove directory '%s'? ", path))
            return ret;
        if (rmdir(path) < 0) {
            /* A child the user kept makes this fail: not worth a message */
            if (!(o->interactive && errno == ENOTEMPTY))
                warn("%s", path);
            return -1;
        }
        if (o->verbose)
            printf("removed directory '%s'\n", path);
        return ret;
    }

    if (o->interactive && !cu_confirm("remove '%s'? ", path))
        return 0;
    if (unlink(path) < 0) {
        warn("%s", path);
        return -1;
    }
    if (o->verbose)
        printf("removed '%s'\n", path);
    return 0;
}

static void preserve(const char *dst, const struct stat *ss)
{
    struct utimbuf ut = { .actime = ss->st_atime, .modtime = ss->st_mtime };

    /* Ownership may legitimately fail for non-root users */
    (void) chown(dst, ss->st_uid, ss->st_gid);
    if (chmod(dst, ss->st_mode & 07777) < 0)
        warn("%s", dst);
    if (utime(dst, &ut) < 0)
        warn("%s", dst);
}

static int copy_any(const char *src, const char *dst, const struct cu_cp_opts *o, int top);

static int copy_dir(const char *src, const char *dst, const struct stat *ss,
                    int dst_exists, const struct cu_cp_opts *o)
{
    char **names;
    int ret = 0;

    if (dst_exists) {
        if (cu_is_inside(dst, src)) {
            warnx("cannot copy a directory, '%s', into itself, '%s'", src, dst);
            return -1;
        }
    } else {
        char *parent = cu_parent(dst);
        if (cu_is_inside(parent, src)) {
            warnx("cannot copy a directory, '%s', into itself, '%s'", src, dst);
            free(parent);
            return -1;
        }
        free(parent);
        if (mkdir(dst, (ss->st_mode & 07777) | S_IRWXU) < 0) {
            warn("%s", dst);
            return -1;
        }
        if (o->verbose)
            printf("'%s' -> '%s'\n", src, dst);
    }

    names = list_dir(src);
    if (names == NULL) {
        warn("%s", src);
        return -1;
    }
    for (char **p = names; *p; p++) {
        char *s = cu_join(src, *p), *d = cu_join(dst, *p);
        if (copy_any(s, d, o, 0) < 0)
            ret = -1;
        free(s);
        free(d);
    }
    free_list(names);
    if (o->preserve)
        preserve(dst, ss);
    else if (!dst_exists && (ss->st_mode & S_IRWXU) != S_IRWXU) {
        /* Created with u+rwx to fill it: now the source permissions */
        mode_t mask = umask(0);
        umask(mask);
        chmod(dst, ss->st_mode & 07777 & ~mask);
    }
    return ret;
}

/* Recreates the symbolic link src at dst */
static int copy_link(const char *src, const char *dst, int dst_exists, const struct cu_cp_opts *o)
{
    char target[4096];
    ssize_t n = readlink(src, target, sizeof target - 1);

    if (n < 0) {
        warn("%s", src);
        return -1;
    }
    target[n] = '\0';
    if (dst_exists) {
        if (o->no_clobber)
            return 0;
        if (o->interactive && !cu_confirm("overwrite '%s'? ", dst))
            return 0;
        unlink(dst);
    }
    if (symlink(target, dst) < 0) {
        warn("%s", dst);
        return -1;
    }
    if (o->verbose)
        printf("'%s' -> '%s'\n", src, dst);
    return 0;
}

int cu_copy(const char *src, const char *dst, const struct cu_cp_opts *o)
{
    return copy_any(src, dst, o, 1);
}

static int copy_any(const char *src, const char *dst, const struct cu_cp_opts *o, int top)
{
    struct stat ss, ds;
    int dst_exists, in, out, r;
    int follow = o->deref == CU_DEREF_ALL || (o->deref == CU_DEREF_ARGS && top);

    if ((follow ? stat(src, &ss) : lstat(src, &ss)) < 0) {
        warn("%s", src);
        return -1;
    }
    dst_exists = lstat(dst, &ds) == 0;
    if (S_ISLNK(ss.st_mode))
        return copy_link(src, dst, dst_exists, o);
    if (dst_exists && S_ISLNK(ds.st_mode) && stat(dst, &ds) < 0) {
        /* Dangling link as destination: replace the link itself */
        unlink(dst);
        dst_exists = 0;
    }
    if (dst_exists && cu_same_file(src, &ss, dst, &ds)) {
        warnx("'%s' and '%s' are the same file", src, dst);
        return -1;
    }

    if (S_ISDIR(ss.st_mode)) {
        if (!o->recursive) {
            warnx("%s: is a directory (not copied)", src);
            return -1;
        }
        if (dst_exists && !S_ISDIR(ds.st_mode)) {
            warnx("cannot overwrite non-directory '%s' with directory '%s'", dst, src);
            return -1;
        }
        return copy_dir(src, dst, &ss, dst_exists, o);
    }

    if (dst_exists) {
        if (S_ISDIR(ds.st_mode)) {
            warnx("cannot overwrite directory '%s' with non-directory '%s'", dst, src);
            return -1;
        }
        if (o->no_clobber)
            return 0;
        if (o->interactive && !cu_confirm("overwrite '%s'? ", dst))
            return 0;
    }

    in = open(src, O_RDONLY);
    if (in < 0) {
        warn("%s", src);
        return -1;
    }
    out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, ss.st_mode & 0777);
    if (out < 0 && o->force && dst_exists) {
        unlink(dst);
        out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, ss.st_mode & 0777);
    }
    if (out < 0) {
        warn("%s", dst);
        close(in);
        return -1;
    }
    r = cu_copy_fd(in, out);
    if (r == -1)
        warn("%s", src);
    else if (r == -2)
        warn("%s", dst);
    close(in);
    if (close(out) < 0 && r == 0) {
        warn("%s", dst);
        r = -2;
    }
    if (r != 0)
        return -1;
    if (o->preserve)
        preserve(dst, &ss);
    if (o->verbose)
        printf("'%s' -> '%s'\n", src, dst);
    return 0;
}
