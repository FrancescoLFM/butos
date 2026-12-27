#ifndef _SYS_STAT_H
#define _SYS_STAT_H

#include <features.h>
#include <sys/types.h>
#include <butos/time.h>
#include <butos/stat.h>

__BEGIN_DECLS

#define S_IREAD     S_IRUSR
#define S_IWRITE    S_IWUSR
#define S_IEXEC     S_IXUSR
#define ACCESSPERMS (S_IRWXU | S_IRWXG | S_IRWXO)
#define ALLPERMS    (S_ISUID | S_ISGID | S_ISVTX | S_IRWXU | S_IRWXG | S_IRWXO)
#define DEFFILEMODE (S_IRUSR | S_IWUSR | S_IRGRP | S_IWGRP | S_IROTH | S_IWOTH)

#define UTIME_NOW   ((1l << 30) - 1l)
#define UTIME_OMIT  ((1l << 30) - 2l)

int     stat(const char *__b_restrict, struct stat *__b_restrict);
int     fstat(int, struct stat *);
int     lstat(const char *__b_restrict, struct stat *__b_restrict);
int     fstatat(int, const char *__b_restrict, struct stat *__b_restrict, int);
int     chmod(const char *, mode_t);
int     fchmod(int, mode_t);
int     fchmodat(int, const char *, mode_t, int);
int     mkdir(const char *, mode_t);
int     mkdirat(int, const char *, mode_t);
int     mkfifo(const char *, mode_t);
int     mknod(const char *, mode_t, dev_t);
mode_t  umask(mode_t);
int     futimens(int, const struct timespec [2]);
int     utimensat(int, const char *, const struct timespec [2], int);

__END_DECLS

#endif
