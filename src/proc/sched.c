#include <proc/sched.h>
#include <proc/signal.h>
#include <arch/cpu.h>
#include <arch/gdt.h>
#include <arch/pit.h>
#include <arch/panic.h>
#include <mm/vmm.h>
#include <butos/errno.h>

extern void switch_context(uint32_t *save_esp, uint32_t new_esp);

volatile int need_resched = 0;
struct wait_queue poll_wait;

static struct process *idle_proc;
static struct process *rq_head, *rq_tail;
/* Auto-reaped process to free once nothing runs on its kernel stack anymore */
static struct process *reap_pending;

void sched_init(struct process *idle)
{
    idle_proc = idle;
    rq_head = rq_tail = NULL;
}

void sched_enqueue(struct process *p)
{
    uint32_t flags = irq_save();

    if (p != idle_proc && p->state != PROC_READY) {
        p->state = PROC_READY;
        p->rq_next = NULL;
        if (rq_tail != NULL)
            rq_tail->rq_next = p;
        else
            rq_head = p;
        rq_tail = p;
    }
    irq_restore(flags);
}

static struct process *rq_pop(void)
{
    struct process *p = rq_head;

    if (p != NULL) {
        rq_head = p->rq_next;
        if (rq_head == NULL)
            rq_tail = NULL;
        p->rq_next = NULL;
    }

    return p;
}

int sched_has_ready(void)
{
    return rq_head != NULL;
}

void schedule_tail(void)
{
    fpu_restore(current->fpu);
    if (reap_pending != NULL && reap_pending != current) {
        struct process *p = reap_pending;
        reap_pending = NULL;
        proc_free(p);
    }
}

void schedule(void)
{
    uint32_t flags = irq_save();
    struct process *prev = current, *next;

    if (prev->state == PROC_RUNNING && prev != idle_proc)
        sched_enqueue(prev);
    if (prev->state == PROC_DEAD)
        reap_pending = prev;

    next = rq_pop();
    if (next == NULL)
        next = idle_proc;
    need_resched = 0;
    next->state = PROC_RUNNING;
    next->slice = SCHED_SLICE;

    if (next != prev) {
        fpu_save(prev->fpu);
        current = next;
        tss_set_kernel_stack(next->kstack_top);
        mm_activate(next->mm);
        switch_context(&prev->ctx_esp, next->ctx_esp);
        schedule_tail();
    }
    irq_restore(flags);
}

void sched_idle(void)
{
    for (;;) {
        irq_disable();
        if (sched_has_ready()) {
            schedule();
            continue;
        }
        /* sti takes effect after hlt starts: no wakeup is lost in between */
        __asm__ __volatile__ ("sti \n hlt" : : : "memory");
    }
}

int sleep_on(struct wait_queue *wq, uint32_t timeout)
{
    uint32_t flags = irq_save();
    struct process *p = current;

    if (signal_pending(p)) {
        irq_restore(flags);
        return -EINTR;
    }
    p->state = PROC_SLEEPING;
    p->sleep_wq = wq;
    if (wq != NULL) {
        p->wq_next = wq->head;
        wq->head = p;
    }
    p->timed_out = 0;
    p->wake_tick = timeout ? ticks + timeout : 0;
    if (p->wake_tick == 0 && timeout)
        p->wake_tick = 1;
    schedule();
    p->wake_tick = 0;
    irq_restore(flags);

    if (signal_pending(p))
        return -EINTR;
    if (p->timed_out)
        return -ETIMEDOUT;

    return 0;
}

static void wq_remove(struct wait_queue *wq, struct process *p)
{
    struct process **link = &wq->head;

    while (*link != NULL) {
        if (*link == p) {
            *link = p->wq_next;
            break;
        }
        link = &(*link)->wq_next;
    }
    p->wq_next = NULL;
}

void wake_up(struct wait_queue *wq)
{
    uint32_t flags = irq_save();
    struct process *p = wq->head;

    wq->head = NULL;
    while (p != NULL) {
        struct process *next = p->wq_next;

        p->wq_next = NULL;
        p->sleep_wq = NULL;
        if (p->state == PROC_SLEEPING)
            sched_enqueue(p);
        p = next;
    }
    irq_restore(flags);
}

void wake_process(struct process *p)
{
    uint32_t flags = irq_save();

    if (p->state == PROC_SLEEPING) {
        if (p->sleep_wq != NULL)
            wq_remove(p->sleep_wq, p);
        p->sleep_wq = NULL;
        sched_enqueue(p);
    }
    irq_restore(flags);
}

void sched_tick(struct trapframe *tf)
{
    struct process *p = current;

    if (p != idle_proc) {
        if (TF_FROM_USER(tf))
            p->utime++;
        else
            p->stime++;
        if (p->slice == 0 || --p->slice == 0)
            need_resched = 1;
    }

    for (p = proc_list; p != NULL; p = p->next_all) {
        if (p->state == PROC_SLEEPING && p->wake_tick && (int32_t) (ticks - p->wake_tick) >= 0) {
            p->timed_out = 1;
            p->wake_tick = 0;
            wake_process(p);
        }
        if (p->alarm_tick && (int32_t) (ticks - p->alarm_tick) >= 0) {
            p->alarm_tick = 0;
            signal_send(p, SIGALRM);
        }
    }
    if (sched_has_ready() && current == idle_proc)
        need_resched = 1;
}
