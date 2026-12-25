/* posix_spawn: fork + file actions + exec, exec errors reported through a pipe */

#include <spawn.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/wait.h>
#include "../internal/libc.h"

enum { FA_OPEN, FA_CLOSE, FA_DUP2, FA_CHDIR };

struct fa {
    int     op;
    int     fd;
    int     newfd;
    int     oflag;
    mode_t  mode;
    char   *path;
};

static int add_action(posix_spawn_file_actions_t *fa, struct fa a)
{
    struct fa *v = fa->__actions;

    if (fa->__count == fa->__alloc) {
        int n = fa->__alloc ? fa->__alloc * 2 : 4;
        v = realloc(v, (size_t) n * sizeof *v);
        if (!v)
            return ENOMEM;
        fa->__actions = v;
        fa->__alloc = n;
    }
    v[fa->__count++] = a;
    return 0;
}

int posix_spawn_file_actions_init(posix_spawn_file_actions_t *fa)
{
    fa->__count = fa->__alloc = 0;
    fa->__actions = NULL;
    return 0;
}

int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *fa)
{
    struct fa *v = fa->__actions;
    int i;

    for (i = 0; i < fa->__count; i++)
        free(v[i].path);
    free(v);
    fa->__actions = NULL;
    fa->__count = fa->__alloc = 0;
    return 0;
}

int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *restrict fa, int fd,
                                     const char *restrict path, int oflag, mode_t mode)
{
    struct fa a = { FA_OPEN, fd, 0, oflag, mode, NULL };
    int r;

    if (fd < 0)
        return EBADF;
    if (!(a.path = strdup(path)))
        return ENOMEM;
    if ((r = add_action(fa, a)))
        free(a.path);
    return r;
}

int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *fa, int fd)
{
    struct fa a = { FA_CLOSE, fd, 0, 0, 0, NULL };
    return fd < 0 ? EBADF : add_action(fa, a);
}

int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *fa, int fd, int newfd)
{
    struct fa a = { FA_DUP2, fd, newfd, 0, 0, NULL };
    return fd < 0 || newfd < 0 ? EBADF : add_action(fa, a);
}

int posix_spawn_file_actions_addchdir_np(posix_spawn_file_actions_t *restrict fa, const char *restrict path)
{
    struct fa a = { FA_CHDIR, 0, 0, 0, 0, NULL };
    int r;

    if (!(a.path = strdup(path)))
        return ENOMEM;
    if ((r = add_action(fa, a)))
        free(a.path);
    return r;
}

int posix_spawnattr_init(posix_spawnattr_t *a)
{
    memset(a, 0, sizeof *a);
    return 0;
}

int posix_spawnattr_destroy(posix_spawnattr_t *a)
{
    (void) a;
    return 0;
}

int posix_spawnattr_setflags(posix_spawnattr_t *a, short f)
{
    a->__flags = f;
    return 0;
}

int posix_spawnattr_getflags(const posix_spawnattr_t *restrict a, short *restrict f)
{
    *f = (short) a->__flags;
    return 0;
}

int posix_spawnattr_setpgroup(posix_spawnattr_t *a, pid_t pg)
{
    a->__pgrp = pg;
    return 0;
}

int posix_spawnattr_getpgroup(const posix_spawnattr_t *restrict a, pid_t *restrict pg)
{
    *pg = a->__pgrp;
    return 0;
}

int posix_spawnattr_setsigmask(posix_spawnattr_t *restrict a, const sigset_t *restrict m)
{
    a->__mask = *m;
    return 0;
}

int posix_spawnattr_getsigmask(const posix_spawnattr_t *restrict a, sigset_t *restrict m)
{
    *m = a->__mask;
    return 0;
}

int posix_spawnattr_setsigdefault(posix_spawnattr_t *restrict a, const sigset_t *restrict m)
{
    a->__def = *m;
    return 0;
}

int posix_spawnattr_getsigdefault(const posix_spawnattr_t *restrict a, sigset_t *restrict m)
{
    *m = a->__def;
    return 0;
}

/* Runs in the child: returns only on failure, with errno set */
static void child(int errfd, const char *path, const posix_spawn_file_actions_t *fa,
                  const posix_spawnattr_t *attr, char *const argv[], char *const envp[], int search)
{
    int i;

    if (attr) {
        int f = attr->__flags;
        if ((f & POSIX_SPAWN_SETSID) && setsid() < 0)
            return;
        if ((f & POSIX_SPAWN_SETPGROUP) && setpgid(0, attr->__pgrp) < 0)
            return;
        if ((f & POSIX_SPAWN_RESETIDS) && (setgid(getgid()) < 0 || setuid(getuid()) < 0))
            return;
        if (f & POSIX_SPAWN_SETSIGDEF) {
            struct sigaction sa;
            int s;
            memset(&sa, 0, sizeof sa);
            sa.sa_handler = SIG_DFL;
            for (s = 1; s < NSIG; s++)
                if (sigismember(&attr->__def, s) == 1)
                    sigaction(s, &sa, NULL);
        }
        if ((f & POSIX_SPAWN_SETSIGMASK) && sigprocmask(SIG_SETMASK, &attr->__mask, NULL) < 0)
            return;
    }
    if (fa) {
        struct fa *v = fa->__actions;
        for (i = 0; i < fa->__count; i++) {
            struct fa *a = &v[i];
            int fd;

            /* keep the error pipe away from the descriptors being set up */
            if ((a->op == FA_DUP2 && a->newfd == errfd) || (a->op == FA_OPEN && a->fd == errfd)) {
                int n = fcntl(errfd, F_DUPFD_CLOEXEC, 3);
                if (n < 0)
                    return;
                close(errfd);
                errfd = n;
            }
            switch (a->op) {
            case FA_CLOSE:
                if (close(a->fd) < 0 && errno != EBADF)
                    return;
                break;
            case FA_DUP2:
                if (a->fd == a->newfd) {
                    int fl = fcntl(a->fd, F_GETFD);
                    if (fl < 0 || fcntl(a->fd, F_SETFD, fl & ~FD_CLOEXEC) < 0)
                        return;
                } else if (dup2(a->fd, a->newfd) < 0)
                    return;
                break;
            case FA_OPEN:
                fd = open(a->path, a->oflag, a->mode);
                if (fd < 0)
                    return;
                if (fd != a->fd) {
                    if (dup2(fd, a->fd) < 0)
                        return;
                    close(fd);
                }
                break;
            case FA_CHDIR:
                if (chdir(a->path) < 0)
                    return;
                break;
            }
        }
    }
    if (search)
        __execvpe(path, argv, envp);
    else
        execve(path, argv, envp);
    {
        int e = errno;
        while (write(errfd, &e, sizeof e) < 0 && errno == EINTR)
            ;
    }
    _exit(127);
}

static int spawn(pid_t *restrict res, const char *restrict path, const posix_spawn_file_actions_t *fa,
                 const posix_spawnattr_t *restrict attr, char *const argv[], char *const envp[], int search)
{
    int p[2], e = 0;
    pid_t pid;
    ssize_t n;

    if (pipe2(p, O_CLOEXEC) < 0)
        return errno;
    pid = fork();
    if (pid < 0) {
        e = errno;
        close(p[0]);
        close(p[1]);
        return e;
    }
    if (pid == 0) {
        close(p[0]);
        child(p[1], path, fa, attr, argv, envp ? envp : environ, search);
        e = errno;
        write(p[1], &e, sizeof e);
        _exit(127);
    }
    close(p[1]);
    do
        n = read(p[0], &e, sizeof e);
    while (n < 0 && errno == EINTR);
    close(p[0]);
    if (n == (ssize_t) sizeof e) {
        /* exec failed: reap the child, report its error */
        int st;
        waitpid(pid, &st, 0);
        return e;
    }
    if (res)
        *res = pid;
    return 0;
}

int posix_spawn(pid_t *restrict res, const char *restrict path, const posix_spawn_file_actions_t *fa,
                const posix_spawnattr_t *restrict attr, char *const argv[restrict], char *const envp[restrict])
{
    return spawn(res, path, fa, attr, argv, envp, 0);
}

int posix_spawnp(pid_t *restrict res, const char *restrict file, const posix_spawn_file_actions_t *fa,
                 const posix_spawnattr_t *restrict attr, char *const argv[restrict], char *const envp[restrict])
{
    return spawn(res, file, fa, attr, argv, envp, 1);
}
