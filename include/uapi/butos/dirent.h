#ifndef _BUTOS_DIRENT_H
#define _BUTOS_DIRENT_H

#include <butos/types.h>

#define BUTOS_NAME_MAX  255

#define DT_UNKNOWN  0
#define DT_FIFO     1
#define DT_CHR      2
#define DT_DIR      4
#define DT_BLK      6
#define DT_REG      8
#define DT_LNK      10
#define DT_SOCK     12

/*
 * Record filled by SYS_getdents: records are packed one after the other,
 * each d_reclen bytes long (a multiple of 4, header + name + NUL).
 * "." and ".." are returned too.
 */
struct butos_dirent {
    __b_ino_t       d_ino;
    __b_off_t       d_off;      /* opaque position of the next record */
    unsigned short  d_reclen;
    unsigned char   d_type;
    char            d_name[];   /* NUL terminated */
};

#endif
