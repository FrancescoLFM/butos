#include <proc/timer.h>
#include <arch/cpu.h>
#include <arch/pit.h>

/* Active timers, the first to expire first */
static struct timer *timers;

void timer_cancel(struct timer *t)
{
    uint32_t flags = irq_save();

    if (t->active) {
        struct timer **link = &timers;

        while (*link != t)
            link = &(*link)->next;
        *link = t->next;
        t->active = 0;
    }
    irq_restore(flags);
}

void timer_set(struct timer *t, uint32_t delay, void (*fn)(void *), void *arg)
{
    uint32_t flags = irq_save();
    struct timer **link = &timers;

    timer_cancel(t);
    t->expires = ticks + MAX(delay, 1u);
    t->fn = fn;
    t->arg = arg;
    t->active = 1;
    while (*link != NULL && (int32_t) ((*link)->expires - t->expires) <= 0)
        link = &(*link)->next;
    t->next = *link;
    *link = t;
    irq_restore(flags);
}

void timers_run(void)
{
    while (timers != NULL && (int32_t) (ticks - timers->expires) >= 0) {
        struct timer *t = timers;

        timers = t->next;
        t->active = 0;
        t->fn(t->arg);
    }
}
