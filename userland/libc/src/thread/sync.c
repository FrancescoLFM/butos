/* Mutexes, condition variables, read-write locks, barriers, spin locks, pthread_once */

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include "../internal/pthread_impl.h"

static int bad_shared(int v)
{
    return v != PTHREAD_PROCESS_PRIVATE && v != PTHREAD_PROCESS_SHARED ? EINVAL : 0;
}

/* ---- mutexes ---- */

int pthread_mutex_init(pthread_mutex_t *restrict m, const pthread_mutexattr_t *restrict attr)
{
    m->__type = attr ? attr->__type : PTHREAD_MUTEX_DEFAULT;
    m->__lock = m->__owner = m->__count = 0;
    return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *m)
{
    return m->__lock ? EBUSY : 0;
}

/* __lock is 0: free, 1: taken, 2: taken and somebody may be waiting */
static int lock(pthread_mutex_t *m, int wait, const struct timespec *deadline)
{
    int seen, err;

    if (m->__type != PTHREAD_MUTEX_NORMAL && m->__owner == __self()->tid) {
        if (m->__type == PTHREAD_MUTEX_ERRORCHECK)
            return wait ? EDEADLK : EBUSY;
        if (m->__count == INT_MAX)
            return EAGAIN;
        m->__count++;
        return 0;
    }
    seen = __sync_val_compare_and_swap(&m->__lock, 0, 1);
    while (seen != 0) {
        if (!wait)
            return EBUSY;
        if (seen == 2 || __sync_val_compare_and_swap(&m->__lock, 1, 2) != 0) {
            err = __futex_wait(&m->__lock, 2, deadline, CLOCK_REALTIME);
            if (err == ETIMEDOUT || err == EINVAL)
                return err;
        }
        seen = __sync_val_compare_and_swap(&m->__lock, 0, 2);
    }
    if (m->__type != PTHREAD_MUTEX_NORMAL) {
        m->__owner = __self()->tid;
        m->__count = 1;
    }
    return 0;
}

int pthread_mutex_lock(pthread_mutex_t *m)
{
    return lock(m, 1, NULL);
}

int pthread_mutex_trylock(pthread_mutex_t *m)
{
    return lock(m, 0, NULL);
}

int pthread_mutex_timedlock(pthread_mutex_t *restrict m, const struct timespec *restrict deadline)
{
    return lock(m, 1, deadline);
}

int pthread_mutex_unlock(pthread_mutex_t *m)
{
    if (m->__type != PTHREAD_MUTEX_NORMAL) {
        if (m->__owner != __self()->tid)
            return EPERM;
        if (--m->__count > 0)
            return 0;
        m->__owner = 0;
    }
    /* Whoever takes it next may destroy it: after the exchange only its address is used */
    if (__sync_lock_test_and_set(&m->__lock, 0) == 2)
        __futex_wake(&m->__lock, 1);
    return 0;
}

int pthread_mutexattr_init(pthread_mutexattr_t *a)
{
    a->__type = PTHREAD_MUTEX_DEFAULT;
    a->__shared = PTHREAD_PROCESS_PRIVATE;
    return 0;
}

int pthread_mutexattr_destroy(pthread_mutexattr_t *a)
{
    (void) a;
    return 0;
}

int pthread_mutexattr_settype(pthread_mutexattr_t *a, int type)
{
    if (type < PTHREAD_MUTEX_NORMAL || type > PTHREAD_MUTEX_ERRORCHECK)
        return EINVAL;
    a->__type = type;
    return 0;
}

int pthread_mutexattr_gettype(const pthread_mutexattr_t *restrict a, int *restrict type)
{
    *type = a->__type;
    return 0;
}

int pthread_mutexattr_setpshared(pthread_mutexattr_t *a, int shared)
{
    a->__shared = shared;
    return bad_shared(shared);
}

int pthread_mutexattr_getpshared(const pthread_mutexattr_t *restrict a, int *restrict shared)
{
    *shared = a->__shared;
    return 0;
}

/* ---- condition variables ---- */

/* __seq counts the signals: who waits sleeps as long as it is what it was with the mutex locked */

int pthread_cond_init(pthread_cond_t *restrict c, const pthread_condattr_t *restrict attr)
{
    c->__clock = attr ? attr->__clock : CLOCK_REALTIME;
    c->__seq = 0;
    return 0;
}

int pthread_cond_destroy(pthread_cond_t *c)
{
    (void) c;
    return 0;
}

int pthread_cond_timedwait(pthread_cond_t *restrict c, pthread_mutex_t *restrict m,
                           const struct timespec *restrict deadline)
{
    int seq = c->__seq, err, relock;

    if (deadline && (deadline->tv_nsec < 0 || deadline->tv_nsec >= 1000000000L))
        return EINVAL;
    err = pthread_mutex_unlock(m);
    if (err)
        return err;
    err = __futex_wait(&c->__seq, seq, deadline, c->__clock);
    /* Woken by a signal handler, or too late to sleep: the caller checks its condition anyway */
    if (err != ETIMEDOUT)
        err = 0;
    relock = pthread_mutex_lock(m);
    return relock ? relock : err;
}

int pthread_cond_wait(pthread_cond_t *restrict c, pthread_mutex_t *restrict m)
{
    return pthread_cond_timedwait(c, m, NULL);
}

int pthread_cond_signal(pthread_cond_t *c)
{
    __sync_fetch_and_add(&c->__seq, 1);
    __futex_wake(&c->__seq, 1);
    return 0;
}

int pthread_cond_broadcast(pthread_cond_t *c)
{
    __sync_fetch_and_add(&c->__seq, 1);
    __futex_wake(&c->__seq, INT_MAX);
    return 0;
}

int pthread_condattr_init(pthread_condattr_t *a)
{
    a->__clock = CLOCK_REALTIME;
    a->__shared = PTHREAD_PROCESS_PRIVATE;
    return 0;
}

int pthread_condattr_destroy(pthread_condattr_t *a)
{
    (void) a;
    return 0;
}

int pthread_condattr_setclock(pthread_condattr_t *a, clockid_t clock)
{
    if (clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC)
        return EINVAL;
    a->__clock = (int) clock;
    return 0;
}

int pthread_condattr_getclock(const pthread_condattr_t *restrict a, clockid_t *restrict clock)
{
    *clock = (clockid_t) a->__clock;
    return 0;
}

int pthread_condattr_setpshared(pthread_condattr_t *a, int shared)
{
    a->__shared = shared;
    return bad_shared(shared);
}

int pthread_condattr_getpshared(const pthread_condattr_t *restrict a, int *restrict shared)
{
    *shared = a->__shared;
    return 0;
}

/* ---- read-write locks ---- */

/* __state is the number of readers, or WRITER */
#define WRITER  INT_MIN

int pthread_rwlock_init(pthread_rwlock_t *restrict l, const pthread_rwlockattr_t *restrict attr)
{
    (void) attr;
    l->__state = l->__waiters = 0;
    return 0;
}

int pthread_rwlock_destroy(pthread_rwlock_t *l)
{
    return l->__state ? EBUSY : 0;
}

/* Sleeps while the state is s */
static int rw_wait(pthread_rwlock_t *l, int s, const struct timespec *deadline)
{
    int err;

    __sync_fetch_and_add(&l->__waiters, 1);
    err = __futex_wait(&l->__state, s, deadline, CLOCK_REALTIME);
    __sync_fetch_and_sub(&l->__waiters, 1);
    return err == ETIMEDOUT || err == EINVAL ? err : 0;
}

int pthread_rwlock_tryrdlock(pthread_rwlock_t *l)
{
    int s;

    while ((s = l->__state) != WRITER) {
        if (s == INT_MAX)
            return EAGAIN;
        if (__sync_bool_compare_and_swap(&l->__state, s, s + 1))
            return 0;
    }
    return EBUSY;
}

int pthread_rwlock_timedrdlock(pthread_rwlock_t *restrict l, const struct timespec *restrict deadline)
{
    int err;

    while ((err = pthread_rwlock_tryrdlock(l)) == EBUSY)
        if ((err = rw_wait(l, WRITER, deadline)) != 0)
            break;
    return err;
}

int pthread_rwlock_rdlock(pthread_rwlock_t *l)
{
    return pthread_rwlock_timedrdlock(l, NULL);
}

int pthread_rwlock_trywrlock(pthread_rwlock_t *l)
{
    return __sync_bool_compare_and_swap(&l->__state, 0, WRITER) ? 0 : EBUSY;
}

int pthread_rwlock_timedwrlock(pthread_rwlock_t *restrict l, const struct timespec *restrict deadline)
{
    int s, err;

    while (pthread_rwlock_trywrlock(l)) {
        s = l->__state;
        if (s != 0 && (err = rw_wait(l, s, deadline)) != 0)
            return err;
    }
    return 0;
}

int pthread_rwlock_wrlock(pthread_rwlock_t *l)
{
    return pthread_rwlock_timedwrlock(l, NULL);
}

int pthread_rwlock_unlock(pthread_rwlock_t *l)
{
    int left;

    if (l->__state == 0)
        return EPERM;
    if (l->__state == WRITER)
        left = __sync_and_and_fetch(&l->__state, 0);
    else
        left = __sync_sub_and_fetch(&l->__state, 1);
    if (left == 0 && l->__waiters)
        __futex_wake(&l->__state, INT_MAX);
    return 0;
}

int pthread_rwlockattr_init(pthread_rwlockattr_t *a)
{
    a->__shared = PTHREAD_PROCESS_PRIVATE;
    return 0;
}

int pthread_rwlockattr_destroy(pthread_rwlockattr_t *a)
{
    (void) a;
    return 0;
}

int pthread_rwlockattr_setpshared(pthread_rwlockattr_t *a, int shared)
{
    a->__shared = shared;
    return bad_shared(shared);
}

int pthread_rwlockattr_getpshared(const pthread_rwlockattr_t *restrict a, int *restrict shared)
{
    *shared = a->__shared;
    return 0;
}

/* ---- barriers ---- */

int pthread_barrier_init(pthread_barrier_t *restrict b, const pthread_barrierattr_t *restrict attr, unsigned count)
{
    (void) attr;
    if (count == 0 || count > INT_MAX)
        return EINVAL;
    b->__count = b->__left = (int) count;
    b->__round = 0;
    return 0;
}

int pthread_barrier_destroy(pthread_barrier_t *b)
{
    (void) b;
    return 0;
}

int pthread_barrier_wait(pthread_barrier_t *b)
{
    int round = b->__round;

    if (__sync_sub_and_fetch(&b->__left, 1) == 0) {
        b->__left = b->__count;
        __sync_fetch_and_add(&b->__round, 1);
        __futex_wake(&b->__round, INT_MAX);
        return PTHREAD_BARRIER_SERIAL_THREAD;
    }
    while (b->__round == round)
        __futex_wait(&b->__round, round, NULL, CLOCK_REALTIME);
    return 0;
}

/* ---- spin locks ---- */

int pthread_spin_init(pthread_spinlock_t *l, int shared)
{
    *l = 0;
    return bad_shared(shared);
}

int pthread_spin_destroy(pthread_spinlock_t *l)
{
    (void) l;
    return 0;
}

int pthread_spin_trylock(pthread_spinlock_t *l)
{
    return __sync_lock_test_and_set(l, 1) ? EBUSY : 0;
}

/* There is one CPU: whoever has the lock needs it more than we do */
int pthread_spin_lock(pthread_spinlock_t *l)
{
    while (pthread_spin_trylock(l))
        sched_yield();
    return 0;
}

int pthread_spin_unlock(pthread_spinlock_t *l)
{
    __sync_lock_release(l);
    return 0;
}

/* ---- pthread_once ---- */

enum { ONCE_RUNNING = 1, ONCE_DONE };

int pthread_once(pthread_once_t *once, void (*fn)(void))
{
    volatile int *state = once;

    while (*state != ONCE_DONE) {
        if (__sync_bool_compare_and_swap(state, PTHREAD_ONCE_INIT, ONCE_RUNNING)) {
            fn();
            __sync_lock_test_and_set(state, ONCE_DONE);
            __futex_wake(state, INT_MAX);
        } else {
            __futex_wait(state, ONCE_RUNNING, NULL, CLOCK_REALTIME);
        }
    }
    return 0;
}
