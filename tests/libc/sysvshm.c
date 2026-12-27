/* Shared memory of System V */

#include <sys/shm.h>
#include <sys/wait.h>
#include <unistd.h>
#include "t.h"

int main(void)
{
    int id = shmget(IPC_PRIVATE, 10000, IPC_CREAT | 0600), other, st;
    struct shmid_ds ds;
    char *p, *q;
    pid_t pid;

    CHECK(id >= 0, "shmget");
    p = shmat(id, NULL, 0);
    CHECK(p != (char *) -1 && p[0] == 0 && p[9999] == 0, "shmat");
    q = shmat(id, NULL, SHM_RDONLY);
    CHECK(q != (char *) -1 && q != p, "attached twice");
    strcpy(p + 5000, "here");
    CHECK(!strcmp(q + 5000, "here"), "same memory");
    CHECK(shmctl(id, IPC_STAT, &ds) == 0 && ds.shm_segsz == 10000 && ds.shm_nattch == 2 && ds.shm_perm.uid == getuid() &&
          ds.shm_perm.mode == 0600, "IPC_STAT");
    pid = fork();
    if (pid == 0) {
        char *r = shmat(id, NULL, 0);

        if (r == (char *) -1 || strcmp(r + 5000, "here"))
            _exit(1);
        strcpy(r, "child");
        /* Another user can't */
        _exit(setuid(1234) == 0 && shmat(id, NULL, 0) == (void *) -1 && errno == EACCES ? 0 : 2);
    }
    CHECK(waitpid(pid, &st, 0) == pid && st == 0 && !strcmp(q, "child"), "in another process: %x", st);
    CHECK(shmctl(id, IPC_RMID, NULL) == 0 && !strcmp(p, "child"), "still there after IPC_RMID");
    CHECK(shmdt(p) == 0 && shmdt(q) == 0 && shmdt(q) < 0 && errno == EINVAL, "shmdt");
    CHECK(shmat(id, NULL, 0) == (void *) -1 && errno == EINVAL, "gone");

    CHECK(shmget(4242, 100, 0600) < 0 && errno == ENOENT, "no such key");
    id = shmget(4242, 100, IPC_CREAT | 0600);
    other = shmget(4242, 0, 0);
    CHECK(id >= 0 && other == id, "by key");
    CHECK(shmget(4242, 100, IPC_CREAT | IPC_EXCL | 0600) < 0 && errno == EEXIST, "IPC_EXCL");
    CHECK(shmget(4242, 5000, 0600) < 0 && errno == EINVAL, "too big");
    CHECK(shmctl(id, IPC_RMID, NULL) == 0, "removed");
    CHECK(ftok("/", 1) != ftok("/", 2) && ftok("/none", 1) == -1, "ftok");
    return t_done("sysvshm");
}
