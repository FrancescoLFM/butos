#ifndef _BUTOS_STAT_H
#define _BUTOS_STAT_H

#include <butos/types.h>

#define S_IFMT      0170000
#define S_IFSOCK    0140000
#define S_IFLNK     0120000
#define S_IFREG     0100000
#define S_IFBLK     0060000
#define S_IFDIR     0040000
#define S_IFCHR     0020000
#define S_IFIFO     0010000
#define S_ISUID     04000
#define S_ISGID     02000
#define S_ISVTX     01000
#define S_IRWXU     00700
#define S_IRUSR     00400
#define S_IWUSR     00200
#define S_IXUSR     00100
#define S_IRWXG     00070
#define S_IRGRP     00040
#define S_IWGRP     00020
#define S_IXGRP     00010
#define S_IRWXO     00007
#define S_IROTH     00004
#define S_IWOTH     00002
#define S_IXOTH     00001

#define S_ISREG(m)  (((m) & S_IFMT) == S_IFREG)
#define S_ISDIR(m)  (((m) & S_IFMT) == S_IFDIR)
#define S_ISCHR(m)  (((m) & S_IFMT) == S_IFCHR)
#define S_ISBLK(m)  (((m) & S_IFMT) == S_IFBLK)
#define S_ISFIFO(m) (((m) & S_IFMT) == S_IFIFO)
#define S_ISLNK(m)  (((m) & S_IFMT) == S_IFLNK)
#define S_ISSOCK(m) (((m) & S_IFMT) == S_IFSOCK)

struct stat {
    __b_dev_t       st_dev;
    __b_ino_t       st_ino;
    __b_mode_t      st_mode;
    __b_nlink_t     st_nlink;
    __b_uid_t       st_uid;
    __b_gid_t       st_gid;
    __b_dev_t       st_rdev;
    __b_off_t       st_size;
    __b_blksize_t   st_blksize;
    __b_blkcnt_t    st_blocks;      /* 512 byte blocks */
    __b_time_t      st_atime;
    __b_time_t      st_mtime;
    __b_time_t      st_ctime;
};

struct statvfs {
    unsigned long   f_bsize;
    unsigned long   f_frsize;
    __b_fsblkcnt_t  f_blocks;
    __b_fsblkcnt_t  f_bfree;
    __b_fsblkcnt_t  f_bavail;
    __b_fsfilcnt_t  f_files;
    __b_fsfilcnt_t  f_ffree;
    __b_fsfilcnt_t  f_favail;
    unsigned long   f_fsid;
    unsigned long   f_flag;
    unsigned long   f_namemax;
    char            f_fstype[16];   /* butos extension: "fat32", "tmpfs"... */
};

#define ST_RDONLY   1
#define ST_NOSUID   2

struct utimbuf {
    __b_time_t actime;
    __b_time_t modtime;
};

#endif
