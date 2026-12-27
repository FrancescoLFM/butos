#include <proc/futex.h>
#include <proc/proc.h>
#include <proc/sched.h>
#include <proc/signal.h>
#include <arch/pit.h>
#include <arch/uaccess.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <sys/syscall.h>
#include <butos/errno.h>

#define BUCKETS     64

/* Lives on the kernel stack of the thread that waits. Interrupt handlers never touch these */
struct waiter {
    struct waiter *next;
    const void *space;          /* the word: address space, or object if it is shared memory... */
    uintptr_t at;               /* ...and address or offset in it */
    int woken;
    struct wait_queue wq;
};

static struct waiter *buckets[BUCKETS];

static struct waiter **find_key(uintptr_t addr, struct waiter *key)
{
    struct vma *v = mm_find_vma(current->mm, addr);

    if (v != NULL && v->shared && v->obj != NULL) {
        key->space = v->obj;
        key->at = v->pgoff * PAGE_SIZE + (addr - v->start);
    } else {
        key->space = current->mm;
        key->at = addr;
    }

    return &buckets[((key->at >> 2) ^ ((uintptr_t) key->space >> 5)) % BUCKETS];
}

/* Ticks from now to an absolute time, 0 if it has come */
static int ticks_left(const struct timespec *deadline, int clock, uint32_t *left)
{
    struct timespec now, d = *deadline;

    if (d.tv_nsec < 0 || d.tv_nsec >= 1000000000L)
        return -EINVAL;
    if (clock == CLOCK_REALTIME)
        time_realtime(&now);
    else if (clock == CLOCK_MONOTONIC)
        time_monotonic(&now);
    else
        return -EINVAL;
    *left = 0;
    if (d.tv_sec < now.tv_sec || (d.tv_sec == now.tv_sec && d.tv_nsec <= now.tv_nsec))
        return 0;
    d.tv_sec -= now.tv_sec;
    d.tv_nsec -= now.tv_nsec;
    if (d.tv_nsec < 0) {
        d.tv_nsec += 1000000000L;
        d.tv_sec--;
    }

    return timespec_to_ticks(&d, left);
}

int futex_wait(uintptr_t addr, int val, const struct timespec *deadline, int clock)
{
    struct waiter w = { 0 }, **bucket, **link;
    uint32_t left = 0;
    int now, err;

    if (copy_from_user(&now, (void *) addr, sizeof(now)))
        return -EFAULT;
    if (now != val)
        return -EAGAIN;
    bucket = find_key(addr, &w);
    /* At the end: wakes go by order of arrival */
    for (link = bucket; *link != NULL; link = &(*link)->next)
        ;
    *link = &w;
    for (;;) {
        err = 0;
        if (deadline != NULL) {
            err = ticks_left(deadline, clock, &left);
            if (!err && left == 0)
                err = -ETIMEDOUT;
            if (err)
                break;
        }
        err = sleep_on(&w.wq, left);
        /* The one that woke it took it off the list */
        if (w.woken)
            return 0;
        if (err == -EINTR) {
            err = -ERESTARTSYS;
            break;
        }
    }
    for (link = bucket; *link != &w; link = &(*link)->next)
        ;
    *link = w.next;

    return err;
}

int futex_wake(uintptr_t addr, int count)
{
    struct waiter key, **link = find_key(addr, &key);
    int n = 0;

    while (*link != NULL && n < count) {
        struct waiter *w = *link;

        if (w->space != key.space || w->at != key.at) {
            link = &w->next;
            continue;
        }
        *link = w->next;
        w->woken = 1;
        wake_up(&w->wq);
        n++;
    }

    return n;
}
