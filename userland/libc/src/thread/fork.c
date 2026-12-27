/* fork and what threads make of it */

#include <errno.h>
#include <pthread.h>
#include <unistd.h>
#include "../internal/ldso.h"
#include "../internal/lock.h"
#include "../internal/pthread_impl.h"
#include "../internal/syscall.h"

#define ATFORK_MAX  32

static struct {
    void (*prepare)(void), (*parent)(void), (*child)(void);
} handlers[ATFORK_MAX];
static int nhandlers;
static volatile int handlers_lock;

int pthread_atfork(void (*prepare)(void), void (*parent)(void), void (*child)(void))
{
    int err = ENOMEM;

    LOCK(&handlers_lock);
    if (nhandlers < ATFORK_MAX) {
        handlers[nhandlers].prepare = prepare;
        handlers[nhandlers].parent = parent;
        handlers[nhandlers].child = child;
        nhandlers++;
        err = 0;
    }
    UNLOCK(&handlers_lock);
    return err;
}

/* The child has only the thread that called fork: the locks it needs must not be in the hands of another */
static volatile int *const locks[] = { &__atexit_lock, &__keys_lock, &__stdio_list_lock, &__malloc_lock };
#define NLOCKS  ((int) (sizeof locks / sizeof locks[0]))

pid_t fork(void)
{
    pid_t pid;
    int n = nhandlers;

    for (int i = n; i-- > 0; )
        if (handlers[i].prepare)
            handlers[i].prepare();
    __dl_lock();
    for (int i = 0; i < NLOCKS; i++)
        LOCK(locks[i]);
    pid = (pid_t) __sc0(SYS_fork);
    if (pid == 0) {
        __self()->tid = (int) __syscall0(SYS_gettid);
        __pthread_forked();
        for (int i = 0; i < NLOCKS; i++)
            *locks[i] = 0;
        handlers_lock = 0;
        __stdio_reset_locks();
    } else {
        for (int i = NLOCKS; i-- > 0; )
            UNLOCK(locks[i]);
    }
    __dl_unlock();
    for (int i = 0; i < n; i++) {
        void (*fn)(void) = pid == 0 ? handlers[i].child : handlers[i].parent;

        if (fn)
            fn();
    }
    return pid;
}

pid_t vfork(void)
{
    return fork();
}
