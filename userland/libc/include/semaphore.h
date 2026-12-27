#ifndef _SEMAPHORE_H
#define _SEMAPHORE_H

#include <features.h>
#include <time.h>

/* Unnamed semaphores; in MAP_SHARED memory they work among processes */

__BEGIN_DECLS

typedef struct { volatile int __value; } sem_t;

int sem_init(sem_t *, int, unsigned);
int sem_destroy(sem_t *);
int sem_wait(sem_t *);
int sem_trywait(sem_t *);
int sem_timedwait(sem_t *__b_restrict, const struct timespec *__b_restrict);
int sem_post(sem_t *);
int sem_getvalue(sem_t *__b_restrict, int *__b_restrict);

__END_DECLS

#endif
