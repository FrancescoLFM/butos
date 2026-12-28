#ifndef PROC_SCHED_H
#define PROC_SCHED_H

#include <proc/proc.h>

/*
 * Round-robin scheduler. The kernel is not preemptible: a thread gives up
 * the CPU only when it sleeps (sleep_on) or exits, or on its way back to
 * user mode when the timer has set need_resched.
 */

/* Ticks a thread runs before need_resched is set */
#define SCHED_SLICE     5

extern volatile int need_resched;

void sched_init(struct thread *idle);
/* Makes t READY and appends it to the run queue */
void sched_enqueue(struct thread *t);
/* Switches to the next READY thread (the idle one if none); the current one must already be
   SLEEPING/STOPPED/DEAD to give up the CPU, or RUNNING to go back in the queue */
void schedule(void);
/* Second half of a context switch, also run by fork_trampoline */
void schedule_tail(void);
/* Timer tick: accounting, timeouts, alarms, time slice */
void sched_tick(struct trapframe *tf);
/* How the ticks since the boot were spent */
enum { CPU_USER, CPU_SYSTEM, CPU_IDLE };
extern uint32_t cpu_ticks[3];
/* Idle loop of the boot context, never returns */
__noreturn void sched_idle(void);
/* The boot context leaves the processor to the others until ready() isn't 0 anymore: 0, or -ETIMEDOUT */
int sched_wait(int (*ready)(void), uint32_t timeout);
/* Whether a thread is waiting in the run queue */
int sched_has_ready(void);

/*
 * Puts the current thread to sleep on wq (may be NULL) for at most timeout
 * ticks (0: no timeout). Returns 0 when woken, -EINTR if a signal is pending
 * (also before sleeping) or the thread has to end, -ETIMEDOUT. Callers recheck their condition in a
 * loop; conditions changed by interrupt handlers must be checked with
 * interrupts disabled (irq_save) so a wakeup can't be lost.
 */
int sleep_on(struct wait_queue *wq, uint32_t timeout);
/* Wakes every thread sleeping on wq */
void wake_up(struct wait_queue *wq);
/* Wakes t if it is sleeping (signal delivery, timeouts) */
void wake_thread(struct thread *t);

/* Woken on any pipe or console event, poll sleeps here */
extern struct wait_queue poll_wait;

#endif
