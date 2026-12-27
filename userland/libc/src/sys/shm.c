/*
 * <sys/shm.h>: a segment is a file of /tmp, which is in memory, and to attach
 * it is to map the file. Its number is in the name; those with a key get theirs
 * from it. A removed segment stays until the last process detaches it, but, as
 * in POSIX and not in Linux, nobody can attach it anymore.
 */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/shm.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../internal/lock.h"

#define WITH_KEY    0x40000000

/* What this process has attached */
struct attached {
    struct attached *next;
    void *addr;
    size_t len;
    int id;
};

static struct attached *list;
static volatile int lock;

static char *path_of(char *buf, int id)
{
    sprintf(buf, "/tmp/.shm-%08x", (unsigned) id);
    return buf;
}

static int open_segment(int id, int flags, struct stat *st)
{
    char path[32];
    int fd = open(path_of(path, id), flags | O_NOFOLLOW | O_CLOEXEC);

    if (fd < 0) {
        if (errno == ENOENT || errno == ELOOP)
            errno = EINVAL;
        return -1;
    }
    if (fstat(fd, st) == 0 && S_ISREG(st->st_mode))
        return fd;
    close(fd);
    errno = EINVAL;
    return -1;
}

key_t ftok(const char *path, int id)
{
    struct stat st;

    if (stat(path, &st) < 0)
        return -1;
    return (key_t) ((st.st_ino & 0xFFFF) | (st.st_dev & 0xFF) << 16 | (id & 0xFF) << 24);
}

int shmget(key_t key, size_t size, int flags)
{
    int id = (key & 0x3FFFFFFF) | WITH_KEY, fd = -1;
    char path[32];
    struct stat st;

    if (key != IPC_PRIVATE) {
        fd = open_segment(id, O_RDONLY, &st);
        if (fd >= 0) {
            close(fd);
            if ((flags & IPC_CREAT) && (flags & IPC_EXCL))
                errno = EEXIST;
            else if (size > (size_t) st.st_size)
                errno = EINVAL;
            else
                return id;
            return -1;
        }
        if (errno != EINVAL)
            return -1;
        if (!(flags & IPC_CREAT)) {
            errno = ENOENT;
            return -1;
        }
    }
    if (size == 0 || size > INT_MAX) {
        errno = EINVAL;
        return -1;
    }
    for (int tries = 0; fd < 0 && tries < 100; tries++) {
        if (key == IPC_PRIVATE)
            id = (int) (arc4random() & 0x3FFFFFFF);
        fd = open(path_of(path, id), O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0 && (errno != EEXIST || key != IPC_PRIVATE))
            return -1;
    }
    if (fd < 0)
        return -1;
    if (ftruncate(fd, (off_t) size) < 0 || fchmod(fd, (mode_t) flags & 0777) < 0) {
        int err = errno;

        unlink(path);
        close(fd);
        errno = err == EFBIG ? ENOMEM : err;
        return -1;
    }
    close(fd);
    return id;
}

void *shmat(int id, const void *at, int flags)
{
    int ro = (flags & SHM_RDONLY) != 0, fd;
    struct attached *a;
    struct stat st;
    void *p = MAP_FAILED;

    if (at && (flags & SHM_RND))
        at = (const void *) ((unsigned long) at & ~(SHMLBA - 1UL));
    if ((unsigned long) at % SHMLBA) {
        errno = EINVAL;
        return (void *) -1;
    }
    fd = open_segment(id, ro ? O_RDONLY : O_RDWR, &st);
    if (fd < 0)
        return (void *) -1;
    a = malloc(sizeof *a);
    if (a)
        p = mmap((void *) at, (size_t) st.st_size, ro ? PROT_READ : PROT_READ | PROT_WRITE,
                 MAP_SHARED | (at ? MAP_FIXED : 0), fd, 0);
    close(fd);
    if (p == MAP_FAILED) {
        free(a);
        errno = ENOMEM;
        return (void *) -1;
    }
    a->addr = p;
    a->len = (size_t) st.st_size;
    a->id = id;
    LOCK(&lock);
    a->next = list;
    list = a;
    UNLOCK(&lock);
    return p;
}

int shmdt(const void *addr)
{
    struct attached **link, *a;

    LOCK(&lock);
    for (link = &list; (a = *link) && a->addr != addr; link = &a->next)
        ;
    if (a)
        *link = a->next;
    UNLOCK(&lock);
    if (!a) {
        errno = EINVAL;
        return -1;
    }
    munmap(a->addr, a->len);
    free(a);
    return 0;
}

int shmctl(int id, int cmd, struct shmid_ds *ds)
{
    char path[32];
    struct stat st;

    path_of(path, id);
    if (lstat(path, &st) < 0 || !S_ISREG(st.st_mode)) {
        errno = EINVAL;
        return -1;
    }
    switch (cmd) {
    case IPC_RMID:
        return unlink(path);
    case IPC_SET:
        if (chmod(path, ds->shm_perm.mode & 0777) < 0)
            return -1;
        return st.st_uid == ds->shm_perm.uid && st.st_gid == ds->shm_perm.gid ? 0 :
               chown(path, ds->shm_perm.uid, ds->shm_perm.gid);
    case IPC_STAT:
        memset(ds, 0, sizeof *ds);
        ds->shm_perm.uid = ds->shm_perm.cuid = st.st_uid;
        ds->shm_perm.gid = ds->shm_perm.cgid = st.st_gid;
        ds->shm_perm.mode = (unsigned short) (st.st_mode & 0777);
        ds->shm_segsz = (size_t) st.st_size;
        ds->shm_atime = st.st_atime;
        ds->shm_ctime = st.st_ctime;
        LOCK(&lock);
        for (struct attached *a = list; a; a = a->next)
            ds->shm_nattch += a->id == id;
        UNLOCK(&lock);
        return 0;
    }
    errno = EINVAL;
    return -1;
}
