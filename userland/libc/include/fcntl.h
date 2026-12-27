#ifndef _FCNTL_H
#define _FCNTL_H

#include <features.h>
#include <sys/types.h>
#include <butos/fcntl.h>

__BEGIN_DECLS

struct flock {
    short   l_type;
    short   l_whence;
    off_t   l_start;
    off_t   l_len;
    pid_t   l_pid;
};

#define F_RDLCK 0
#define F_WRLCK 1
#define F_UNLCK 2

#define AT_SYMLINK_NOFOLLOW 0x100
#define AT_REMOVEDIR        0x200
#define AT_EACCESS          0x200
#define AT_SYMLINK_FOLLOW   0x400

#define O_SEARCH O_RDONLY
#define O_EXEC   O_RDONLY
#define O_RSYNC  O_SYNC
#define O_DSYNC  O_SYNC
#define O_LARGEFILE 0
#define O_BINARY 0
#define O_TEXT   0

/* BSD names */
#define FAPPEND     O_APPEND
#define FNDELAY     O_NONBLOCK
#define FNONBLOCK   O_NONBLOCK

#define POSIX_FADV_NORMAL     0
#define POSIX_FADV_RANDOM     1
#define POSIX_FADV_SEQUENTIAL 2
#define POSIX_FADV_WILLNEED   3
#define POSIX_FADV_DONTNEED   4
#define POSIX_FADV_NOREUSE    5

int open(const char *, int, ...);
int openat(int, const char *, int, ...);
int creat(const char *, mode_t);
int fcntl(int, int, ...);
int posix_fadvise(int, off_t, off_t, int);
int posix_fallocate(int, off_t, off_t);

__END_DECLS

#endif
