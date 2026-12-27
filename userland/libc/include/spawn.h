#ifndef _SPAWN_H
#define _SPAWN_H

#include <features.h>
#include <sys/types.h>
#include <signal.h>

__BEGIN_DECLS

#define POSIX_SPAWN_RESETIDS    0x01
#define POSIX_SPAWN_SETPGROUP   0x02
#define POSIX_SPAWN_SETSIGDEF   0x04
#define POSIX_SPAWN_SETSIGMASK  0x08
#define POSIX_SPAWN_SETSCHEDPARAM 0x10
#define POSIX_SPAWN_SETSCHEDULER 0x20
#define POSIX_SPAWN_SETSID      0x80

typedef struct {
    int         __flags;
    pid_t       __pgrp;
    sigset_t    __def;
    sigset_t    __mask;
} posix_spawnattr_t;

typedef struct {
    int     __count;
    int     __alloc;
    void   *__actions;
} posix_spawn_file_actions_t;

int posix_spawn(pid_t *__b_restrict, const char *__b_restrict,
                const posix_spawn_file_actions_t *, const posix_spawnattr_t *__b_restrict,
                char *const [__b_restrict], char *const [__b_restrict]);
int posix_spawnp(pid_t *__b_restrict, const char *__b_restrict,
                 const posix_spawn_file_actions_t *, const posix_spawnattr_t *__b_restrict,
                 char *const [__b_restrict], char *const [__b_restrict]);

int posix_spawnattr_init(posix_spawnattr_t *);
int posix_spawnattr_destroy(posix_spawnattr_t *);
int posix_spawnattr_setflags(posix_spawnattr_t *, short);
int posix_spawnattr_getflags(const posix_spawnattr_t *__b_restrict, short *__b_restrict);
int posix_spawnattr_setpgroup(posix_spawnattr_t *, pid_t);
int posix_spawnattr_getpgroup(const posix_spawnattr_t *__b_restrict, pid_t *__b_restrict);
int posix_spawnattr_setsigmask(posix_spawnattr_t *__b_restrict, const sigset_t *__b_restrict);
int posix_spawnattr_getsigmask(const posix_spawnattr_t *__b_restrict, sigset_t *__b_restrict);
int posix_spawnattr_setsigdefault(posix_spawnattr_t *__b_restrict, const sigset_t *__b_restrict);
int posix_spawnattr_getsigdefault(const posix_spawnattr_t *__b_restrict, sigset_t *__b_restrict);

int posix_spawn_file_actions_init(posix_spawn_file_actions_t *);
int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *);
int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *__b_restrict, int,
                                     const char *__b_restrict, int, mode_t);
int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *, int);
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *, int, int);
int posix_spawn_file_actions_addchdir_np(posix_spawn_file_actions_t *__b_restrict,
                                         const char *__b_restrict);

__END_DECLS

#endif
