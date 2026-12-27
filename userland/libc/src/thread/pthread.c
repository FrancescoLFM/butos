/* Threads: creation and end, attributes, thread-specific data */

#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "../internal/lock.h"
#include "../internal/pthread_impl.h"
#include <butos/syscall_raw.h>

#define PAGE            4096
#define DEFAULT_STACK   (2u << 20)
#define ROUND(n)        (((n) + PAGE - 1) & ~(size_t) (PAGE - 1))

/* Threads that have not ended: the last one takes the process with it */
static volatile int alive = 1;

pthread_t pthread_self(void)
{
    return (pthread_t) __self();
}

int pthread_equal(pthread_t a, pthread_t b)
{
    return a == b;
}

static void run_destructors(struct __pthread *);

/* The kernel starts the thread here, with nothing on its stack */
static void entry(void)
{
    struct __pthread *t = __self();

    pthread_exit(t->start(t->arg));
}

int pthread_create(pthread_t *restrict res, const pthread_attr_t *restrict attr, void *(*start)(void *),
                   void *restrict arg)
{
    static const pthread_attr_t defaults = { PTHREAD_CREATE_JOINABLE, DEFAULT_STACK, PAGE, NULL };
    size_t extra = __tls_size(), len;
    struct butos_thread args;
    struct __pthread *t;
    char *mem, *map = NULL;
    long r;

    if (!attr)
        attr = &defaults;
    if (attr->__addr) {
        mem = attr->__addr;
        len = attr->__stack;
        if (len < extra + PAGE)
            return EINVAL;
        memset(mem + len - extra, 0, extra);
    } else {
        if (attr->__stack > SIZE_MAX / 2 || attr->__guard > SIZE_MAX / 4)
            return EAGAIN;
        len = ROUND(attr->__guard) + ROUND(attr->__stack + extra);
        r = __syscall6(SYS_mmap, 0, (long) len, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if ((unsigned long) r > -4096UL)
            return EAGAIN;
        map = mem = (char *) r;
        if (__syscall3(SYS_mprotect, r + (long) ROUND(attr->__guard), (long) (len - ROUND(attr->__guard)),
                       PROT_READ | PROT_WRITE)) {
            __syscall2(SYS_munmap, r, (long) len);
            return EAGAIN;
        }
    }
    t = __tls_place(mem + len - extra);
    t->state = attr->__detached ? T_DETACHED : T_JOINABLE;
    t->start = start;
    t->arg = arg;
    t->map = map;
    t->map_len = map ? len : 0;
    t->guard_size = map ? ROUND(attr->__guard) : 0;
    t->stack = mem + t->guard_size;
    t->stack_size = len - t->guard_size;
    *res = (pthread_t) t;

    __libc_threaded = 1;
    __sync_fetch_and_add(&alive, 1);
    args.entry = entry;
    /* As if entry had been called: 16 byte alignment before the return address */
    args.stack = (void *) (((unsigned long) (mem + len - extra) & ~15UL) - 20);
    args.tls = t;
    args.tid = (int *) &t->tid;
    r = __syscall1(SYS_thread_create, (long) &args);
    if (r < 0) {
        __sync_fetch_and_sub(&alive, 1);
        if (map)
            __syscall2(SYS_munmap, (long) map, (long) len);
        return EAGAIN;
    }
    return 0;
}

void pthread_exit(void *value)
{
    struct __pthread *t = __self();
    int state;

    t->result = value;
    run_destructors(t);
    __tls_free(t);
    if (__sync_sub_and_fetch(&alive, 1) == 0)
        exit(0);
    /* From here on somebody may unmap what this thread stands on as soon as its id is cleared */
    state = __sync_lock_test_and_set(&t->state, T_ENDED);
    if (state == T_DETACHED && t->map)
        __syscall2(SYS_thread_exit, (long) t->map, (long) t->map_len);
    if (!t->start) {
        /* The kernel doesn't do it for the main thread */
        t->tid = 0;
        __futex_wake(&t->tid, INT_MAX);
    }
    for (;;)
        __syscall2(SYS_thread_exit, 0, 0);
}

int pthread_join(pthread_t id, void **value)
{
    struct __pthread *t = (struct __pthread *) id;
    int tid;

    if (t == __self())
        return EDEADLK;
    if (t->state == T_DETACHED)
        return EINVAL;
    while ((tid = t->tid) != 0)
        __futex_wait(&t->tid, tid, NULL, CLOCK_REALTIME);
    if (value)
        *value = t->result;
    if (t->map)
        __syscall2(SYS_munmap, (long) t->map, (long) t->map_len);
    return 0;
}

int pthread_detach(pthread_t id)
{
    struct __pthread *t = (struct __pthread *) id;

    switch (__sync_val_compare_and_swap(&t->state, T_JOINABLE, T_DETACHED)) {
    case T_JOINABLE:
        return 0;
    case T_DETACHED:
        return EINVAL;
    default:
        /* It has ended and left its stack to us */
        return pthread_join(id, NULL);
    }
}

/* The child of a fork: whatever thread called it is the only one */
void __pthread_forked(void)
{
    alive = 1;
    __libc_threaded = 0;
}

int pthread_kill(pthread_t id, int sig)
{
    int tid = ((struct __pthread *) id)->tid;

    return tid ? (int) -__syscall2(SYS_tkill, tid, sig) : ESRCH;
}

int pthread_sigmask(int how, const sigset_t *restrict set, sigset_t *restrict old)
{
    return (int) -__syscall3(SYS_sigprocmask, how, (long) set, (long) old);
}

int pthread_getschedparam(pthread_t t, int *restrict policy, struct sched_param *restrict p)
{
    (void) t;
    *policy = SCHED_OTHER;
    p->sched_priority = 0;
    return 0;
}

int pthread_setschedparam(pthread_t t, int policy, const struct sched_param *p)
{
    (void) t;
    return policy != SCHED_OTHER ? EPERM : p->sched_priority != 0 ? EINVAL : 0;
}

/* ---- attributes ---- */

int pthread_attr_init(pthread_attr_t *a)
{
    a->__detached = PTHREAD_CREATE_JOINABLE;
    a->__stack = DEFAULT_STACK;
    a->__guard = PAGE;
    a->__addr = NULL;
    return 0;
}

int pthread_attr_destroy(pthread_attr_t *a)
{
    (void) a;
    return 0;
}

/* The stack of the main thread grows by itself: this is as far as it can get */
int pthread_getattr_np(pthread_t id, pthread_attr_t *a)
{
    struct __pthread *t = (struct __pthread *) id;

    pthread_attr_init(a);
    a->__detached = t->state == T_DETACHED;
    a->__guard = t->guard_size;
    a->__stack = t->stack ? t->stack_size : 8u << 20;
    a->__addr = t->stack ? t->stack : (void *) (0xC0000000UL - (8u << 20));
    return 0;
}

int pthread_attr_setdetachstate(pthread_attr_t *a, int state)
{
    if (state != PTHREAD_CREATE_JOINABLE && state != PTHREAD_CREATE_DETACHED)
        return EINVAL;
    a->__detached = state;
    return 0;
}

int pthread_attr_getdetachstate(const pthread_attr_t *a, int *state)
{
    *state = a->__detached;
    return 0;
}

int pthread_attr_setstacksize(pthread_attr_t *a, size_t size)
{
    if (size < PTHREAD_STACK_MIN)
        return EINVAL;
    a->__stack = size;
    a->__addr = NULL;
    return 0;
}

int pthread_attr_getstacksize(const pthread_attr_t *restrict a, size_t *restrict size)
{
    *size = a->__stack;
    return 0;
}

int pthread_attr_setguardsize(pthread_attr_t *a, size_t size)
{
    a->__guard = size;
    return 0;
}

int pthread_attr_getguardsize(const pthread_attr_t *restrict a, size_t *restrict size)
{
    *size = a->__guard;
    return 0;
}

int pthread_attr_setstack(pthread_attr_t *a, void *addr, size_t size)
{
    if (size < PTHREAD_STACK_MIN)
        return EINVAL;
    a->__addr = addr;
    a->__stack = size;
    return 0;
}

int pthread_attr_getstack(const pthread_attr_t *restrict a, void **restrict addr, size_t *restrict size)
{
    *addr = a->__addr;
    *size = a->__stack;
    return 0;
}

int pthread_attr_setscope(pthread_attr_t *a, int scope)
{
    (void) a;
    return scope == PTHREAD_SCOPE_SYSTEM ? 0 : scope == PTHREAD_SCOPE_PROCESS ? ENOTSUP : EINVAL;
}

int pthread_attr_getscope(const pthread_attr_t *restrict a, int *restrict scope)
{
    (void) a;
    *scope = PTHREAD_SCOPE_SYSTEM;
    return 0;
}

int pthread_attr_setinheritsched(pthread_attr_t *a, int inherit)
{
    (void) a;
    return inherit == PTHREAD_INHERIT_SCHED || inherit == PTHREAD_EXPLICIT_SCHED ? 0 : EINVAL;
}

int pthread_attr_getinheritsched(const pthread_attr_t *restrict a, int *restrict inherit)
{
    (void) a;
    *inherit = PTHREAD_INHERIT_SCHED;
    return 0;
}

int pthread_attr_setschedpolicy(pthread_attr_t *a, int policy)
{
    (void) a;
    return policy == SCHED_OTHER ? 0 : ENOTSUP;
}

int pthread_attr_getschedpolicy(const pthread_attr_t *restrict a, int *restrict policy)
{
    (void) a;
    *policy = SCHED_OTHER;
    return 0;
}

int pthread_attr_setschedparam(pthread_attr_t *restrict a, const struct sched_param *restrict p)
{
    (void) a;
    return p->sched_priority == 0 ? 0 : EINVAL;
}

int pthread_attr_getschedparam(const pthread_attr_t *restrict a, struct sched_param *restrict p)
{
    (void) a;
    p->sched_priority = 0;
    return 0;
}

/* ---- thread-specific data ---- */

static struct {
    int used;
    unsigned generation;    /* values set before the key was deleted and created again are not its own */
    void (*destructor)(void *);
} keys[PTHREAD_KEYS_MAX];
volatile int __keys_lock;

int pthread_key_create(pthread_key_t *key, void (*destructor)(void *))
{
    int err = EAGAIN;

    LOCK(&__keys_lock);
    for (unsigned i = 0; i < PTHREAD_KEYS_MAX && err; i++) {
        if (keys[i].used)
            continue;
        keys[i].generation++;
        keys[i].destructor = destructor;
        keys[i].used = 1;
        *key = i;
        err = 0;
    }
    UNLOCK(&__keys_lock);
    return err;
}

int pthread_key_delete(pthread_key_t key)
{
    if (key >= PTHREAD_KEYS_MAX || !keys[key].used)
        return EINVAL;
    keys[key].used = 0;
    return 0;
}

void *pthread_getspecific(pthread_key_t key)
{
    struct __pthread *t = __self();

    if (key >= PTHREAD_KEYS_MAX || t->keys[key].generation != keys[key].generation)
        return NULL;
    return t->keys[key].value;
}

int pthread_setspecific(pthread_key_t key, const void *value)
{
    struct __pthread *t = __self();

    if (key >= PTHREAD_KEYS_MAX || !keys[key].used)
        return EINVAL;
    t->keys[key].generation = keys[key].generation;
    t->keys[key].value = (void *) value;
    return 0;
}

static void run_destructors(struct __pthread *t)
{
    int again = 1;

    for (int round = 0; again && round < PTHREAD_DESTRUCTOR_ITERATIONS; round++) {
        again = 0;
        for (unsigned i = 0; i < PTHREAD_KEYS_MAX; i++) {
            void *v = keys[i].used ? pthread_getspecific(i) : NULL;

            if (!v)
                continue;
            t->keys[i].value = NULL;
            if (keys[i].destructor) {
                keys[i].destructor(v);
                again = 1;
            }
        }
    }
}
