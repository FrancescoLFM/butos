#ifndef PROC_TIMER_H
#define PROC_TIMER_H

#include <include/def.h>

/*
 * Kernel timers: fn(arg) is called once from the timer interrupt (interrupts
 * disabled, it can't sleep) when `ticks` reaches the deadline. A timer lives
 * inside the object it belongs to, zero-filled when not in use; cancel it
 * before freeing the object. fn may set its own timer again.
 */
struct timer {
    struct timer *next;
    uint32_t expires;
    int active;
    void (*fn)(void *arg);
    void *arg;
};

/* Fires in delay ticks (at least 1), replacing the previous deadline if any */
void timer_set(struct timer *t, uint32_t delay, void (*fn)(void *), void *arg);
void timer_cancel(struct timer *t);
/* Called on every tick */
void timers_run(void);

#endif
