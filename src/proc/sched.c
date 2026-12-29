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

static struct thread *idle_thread;
static struct thread *rq_head, *rq_tail;
/* Thread that ended, to free once nothing runs on its kernel stack anymore */
static struct thread *reap_pending;

void sched_init(struct thread *idle)
{
    idle_thread = idle;
    rq_head = rq_tail = NULL;
}

void sched_enqueue(struct thread *t)
{
    uint32_t flags = irq_save();

    if (t != idle_thread && t->state != THREAD_READY) {
        t->state = THREAD_READY;
        t->rq_next = NULL;
        if (rq_tail != NULL)
            rq_tail->rq_next = t;
        else
            rq_head = t;
        rq_tail = t;
    }
    irq_restore(flags);
}

static struct thread *rq_pop(void)
{
    struct thread *t = rq_head;

    if (t != NULL) {
        rq_head = t->rq_next;
        if (rq_head == NULL)
            rq_tail = NULL;
        t->rq_next = NULL;
    }

    return t;
}

int sched_has_ready(void)
{
    return rq_head != NULL;
}

void schedule_tail(void)
{
    struct thread *dead = reap_pending;

    fpu_restore(current_thread->fpu);
    if (dead != NULL) {
        struct process *p = dead->proc;

        reap_pending = NULL;
        thread_free(dead);
        /* It was the last one of a process nobody waits for */
        if (p->state == PROC_DEAD)
            proc_free(p);
    }
}

void schedule(void)
{
    uint32_t flags = irq_save();
    struct thread *prev = current_thread, *next;

    if (prev->state == THREAD_RUNNING && prev != idle_thread)
        sched_enqueue(prev);
    if (prev->state == THREAD_DEAD)
        reap_pending = prev;

    next = rq_pop();
    if (next == NULL)
        next = idle_thread;
    need_resched = 0;
    next->state = THREAD_RUNNING;
    next->slice = SCHED_SLICE;

    if (next != prev) {
        fpu_save(prev->fpu);
        current_thread = next;
        current = next->proc;
        tss_set_kernel_stack(next->kstack_top);
        gdt_set_tls(next->tls_base);
        mm_activate(current->mm);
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

int sched_wait(int (*ready)(void), uint32_t timeout)
{
    uint32_t start = ticks;

    while (!ready()) {
        if (ticks - start >= timeout)
            return -ETIMEDOUT;
        irq_disable();
        if (sched_has_ready()) {
            schedule();
            irq_enable();
        } else {
            __asm__ __volatile__ ("sti \n hlt" : : : "memory");
        }
    }

    return 0;
}

int sleep_on(struct wait_queue *wq, uint32_t timeout)
{
    uint32_t flags = irq_save();
    struct thread *t = current_thread;

    if (signal_pending(t)) {
        irq_restore(flags);
        return -EINTR;
    }
    t->state = THREAD_SLEEPING;
    t->sleep_wq = wq;
    if (wq != NULL) {
        t->wq_next = wq->head;
        wq->head = t;
    }
    t->timed_out = 0;
    t->wake_tick = timeout ? ticks + timeout : 0;
    if (t->wake_tick == 0 && timeout)
        t->wake_tick = 1;
    schedule();
    t->wake_tick = 0;
    irq_restore(flags);

    if (signal_pending(t))
        return -EINTR;
    if (t->timed_out)
        return -ETIMEDOUT;

    return 0;
}

static void wq_remove(struct wait_queue *wq, struct thread *t)
{
    struct thread **link = &wq->head;

    while (*link != NULL) {
        if (*link == t) {
            *link = t->wq_next;
            break;
        }
        link = &(*link)->wq_next;
    }
    t->wq_next = NULL;
}

void wake_up(struct wait_queue *wq)
{
    uint32_t flags = irq_save();
    struct thread *t = wq->head;

    wq->head = NULL;
    while (t != NULL) {
        struct thread *next = t->wq_next;

        t->wq_next = NULL;
        t->sleep_wq = NULL;
        if (t->state == THREAD_SLEEPING)
            sched_enqueue(t);
        t = next;
    }
    irq_restore(flags);
}

void wake_thread(struct thread *t)
{
    uint32_t flags = irq_save();

    if (t->state == THREAD_SLEEPING) {
        if (t->sleep_wq != NULL)
            wq_remove(t->sleep_wq, t);
        t->sleep_wq = NULL;
        sched_enqueue(t);
    }
    irq_restore(flags);
}

static void check_timeout(struct thread *t)
{
    if (t->state == THREAD_SLEEPING && t->wake_tick && (int32_t) (ticks - t->wake_tick) >= 0) {
        t->timed_out = 1;
        t->wake_tick = 0;
        wake_thread(t);
    }
}

uint32_t cpu_ticks[3];

void sched_tick(struct trapframe *tf)
{
    if (current_thread != idle_thread) {
        struct thread *t = current_thread;

        if (TF_FROM_USER(tf))
            current->utime++;
        else
            current->stime++;
        cpu_ticks[TF_FROM_USER(tf) ? CPU_USER : CPU_SYSTEM]++;
        t->cputime++;
        if (t->slice == 0 || --t->slice == 0)
            need_resched = 1;
    } else {
        cpu_ticks[CPU_IDLE]++;
    }

    for (struct process *p = proc_list; p != NULL; p = p->next_all) {
        for (struct thread *t = p->threads; t != NULL; t = t->next)
            check_timeout(t);
        if (p->alarm_tick && (int32_t) (ticks - p->alarm_tick) >= 0) {
            p->alarm_tick = 0;
            if (p->alarm_interval) {
                p->alarm_tick = ticks + p->alarm_interval;
                if (p->alarm_tick == 0)
                    p->alarm_tick = 1;
            }
            signal_send(p, SIGALRM);
        }
    }
    for (struct process *p = kthread_list; p != NULL; p = p->next_all)
        check_timeout(p->threads);
    if (sched_has_ready() && current_thread == idle_thread)
        need_resched = 1;
}
