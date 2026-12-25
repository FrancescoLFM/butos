/* ftw/nftw */

#include <ftw.h>
#include <dirent.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include <unistd.h>
#include <sys/stat.h>

typedef int (*nftw_fn)(const char *, const struct stat *, int, struct FTW *);

static int walk(char *path, size_t len, nftw_fn fn, int fdlimit, int flags, int level)
{
    struct stat st;
    struct FTW ftw;
    int type, r;
    char *base;

    if (((flags & FTW_PHYS) ? lstat(path, &st) : stat(path, &st)) < 0) {
        if (!(flags & FTW_PHYS) && errno == ENOENT && lstat(path, &st) == 0)
            type = FTW_SLN;
        else
            type = FTW_NS;
    } else if (S_ISDIR(st.st_mode))
        type = (flags & FTW_DEPTH) ? FTW_DP : FTW_D;
    else if (S_ISLNK(st.st_mode))
        type = FTW_SL;
    else
        type = FTW_F;
    base = strrchr(path, '/');
    ftw.base = base && base[1] ? (int) (base - path + 1) : 0;
    ftw.level = level;

    if (type == FTW_D || type == FTW_DP) {
        DIR *d = opendir(path);
        struct dirent *de;

        if (!d) {
            return fn(path, &st, FTW_DNR, &ftw);
        }
        if (type == FTW_D && (r = fn(path, &st, FTW_D, &ftw))) {
            closedir(d);
            return r;
        }
        while ((de = readdir(d))) {
            size_t nl;
            if (de->d_name[0] == '.' && (!de->d_name[1] || (de->d_name[1] == '.' && !de->d_name[2])))
                continue;
            nl = strlen(de->d_name);
            if (len + nl + 2 > PATH_MAX)
                continue;
            if (len && path[len - 1] != '/')
                path[len] = '/', memcpy(path + len + 1, de->d_name, nl + 1);
            else
                memcpy(path + len, de->d_name, nl + 1);
            r = walk(path, strlen(path), fn, fdlimit, flags, level + 1);
            path[len] = 0;
            if (r) {
                closedir(d);
                return r;
            }
        }
        closedir(d);
        if (type == FTW_DP)
            return fn(path, &st, FTW_DP, &ftw);
        return 0;
    }
    return fn(path, &st, type, &ftw);
}

int nftw(const char *dir, nftw_fn fn, int fdlimit, int flags)
{
    char path[PATH_MAX];
    size_t len = strlen(dir);

    if (len >= PATH_MAX) {
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(path, dir, len + 1);
    return walk(path, len, fn, fdlimit, flags, 0);
}

static int (*ftw_fn)(const char *, const struct stat *, int);

static int ftw_adapter(const char *p, const struct stat *st, int type, struct FTW *f)
{
    (void) f;
    return ftw_fn(p, st, type == FTW_SLN ? FTW_NS : type);
}

int ftw(const char *dir, int (*fn)(const char *, const struct stat *, int), int fdlimit)
{
    ftw_fn = fn;
    return nftw(dir, ftw_adapter, fdlimit, 0);
}
