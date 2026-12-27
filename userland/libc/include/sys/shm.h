#ifndef _SYS_SHM_H
#define _SYS_SHM_H

/* Shared memory of System V, made of files in /tmp (src/sys/shm.c) */

#include <features.h>
#include <sys/ipc.h>
#include <time.h>

#define SHM_R           0400
#define SHM_W           0200
#define SHM_RDONLY      010000
#define SHM_RND         020000
#define SHMLBA          4096

typedef unsigned long shmatt_t;

struct shmid_ds {
    struct ipc_perm shm_perm;
    size_t          shm_segsz;
    time_t          shm_atime;
    time_t          shm_dtime;
    time_t          shm_ctime;
    pid_t           shm_cpid;       /* always 0 */
    pid_t           shm_lpid;       /* always 0 */
    shmatt_t        shm_nattch;     /* only whether this process has it */
};

__BEGIN_DECLS

int shmget(key_t, size_t, int);
void *shmat(int, const void *, int);
int shmdt(const void *);
int shmctl(int, int, struct shmid_ds *);

__END_DECLS

#endif
