#ifndef _BUTOS_THREAD_H
#define _BUTOS_THREAD_H

/* SYS_thread_create: the thread starts at entry with ESP = stack, %gs on a segment whose base is
   tls and the signal mask of its creator. *tid (NULL: nothing) is its id as long as it lives, then
   0, and a FUTEX_WAKE on it tells who waits for its end */
struct butos_thread {
    void (*entry)(void);
    void *stack;
    void *tls;
    int *tid;
};

/*
 * SYS_futex: sleeping on a word of memory. FUTEX_WAIT sleeps if *addr is
 * still val, until a FUTEX_WAKE on it (0), a signal (-EINTR) or the deadline,
 * an absolute time of clock (-ETIMEDOUT; NULL: none); -EAGAIN if *addr isn't
 * val. FUTEX_WAKE wakes up to val sleepers, the first ones first, and returns
 * how many. A word in a MAP_SHARED mapping works among processes too.
 */
#define FUTEX_WAIT  0
#define FUTEX_WAKE  1

#endif
