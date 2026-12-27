#ifndef _DIRENT_H
#define _DIRENT_H

#include <features.h>
#include <sys/types.h>
#include <butos/dirent.h>

__BEGIN_DECLS

struct dirent {
    ino_t           d_ino;
    off_t           d_off;
    unsigned short  d_reclen;
    unsigned char   d_type;
    char            d_name[256];
};

typedef struct __butos_dir DIR;

#define MAXNAMLEN 255

DIR    *opendir(const char *);
DIR    *fdopendir(int);
struct dirent *readdir(DIR *);
int     readdir_r(DIR *__b_restrict, struct dirent *__b_restrict, struct dirent **__b_restrict);
int     closedir(DIR *);
void    rewinddir(DIR *);
long    telldir(DIR *);
void    seekdir(DIR *, long);
int     dirfd(DIR *);
int     scandir(const char *, struct dirent ***, int (*)(const struct dirent *),
                int (*)(const struct dirent **, const struct dirent **));
int     alphasort(const struct dirent **, const struct dirent **);
int     versionsort(const struct dirent **, const struct dirent **);
ssize_t getdents(int, void *, size_t);

#define IFTODT(m) (((m) & 0170000) >> 12)
#define DTTOIF(t) ((t) << 12)

__END_DECLS

#endif
