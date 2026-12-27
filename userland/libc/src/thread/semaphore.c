#include <errno.h>
#include <limits.h>
#include <semaphore.h>
#include "../internal/pthread_impl.h"

static int fail(int err)
{
    errno = err;
    return -1;
}

int sem_init(sem_t *s, int shared, unsigned value)
{
    (void) shared;
    if (value > INT_MAX)
        return fail(EINVAL);
    s->__value = (int) value;
    return 0;
}

int sem_destroy(sem_t *s)
{
    (void) s;
    return 0;
}

int sem_trywait(sem_t *s)
{
    int v;

    while ((v = s->__value) > 0)
        if (__sync_bool_compare_and_swap(&s->__value, v, v - 1))
            return 0;
    return fail(EAGAIN);
}

int sem_timedwait(sem_t *restrict s, const struct timespec *restrict deadline)
{
    int saved = errno;

    while (sem_trywait(s)) {
        int err = __futex_wait(&s->__value, 0, deadline, CLOCK_REALTIME);

        if (err && err != EAGAIN)
            return fail(err);
    }
    errno = saved;
    return 0;
}

int sem_wait(sem_t *s)
{
    return sem_timedwait(s, NULL);
}

int sem_post(sem_t *s)
{
    int v;

    do {
        v = s->__value;
        if (v == INT_MAX)
            return fail(EOVERFLOW);
    } while (!__sync_bool_compare_and_swap(&s->__value, v, v + 1));
    /* After this the semaphore may be gone already: only its address is used */
    __futex_wake(&s->__value, 1);
    return 0;
}

int sem_getvalue(sem_t *restrict s, int *restrict value)
{
    *value = s->__value;
    return 0;
}
