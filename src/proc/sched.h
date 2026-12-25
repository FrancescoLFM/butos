#ifndef PROC_SCHED_H
#define PROC_SCHED_H

#include <proc/proc.h>

/*
 * Round-robin scheduler. The kernel is not preemptible: a process gives up
 * the CPU only when it sleeps (sleep_on) or exits, or on its way back to
 * user mode when the timer has set need_resched.
 */

/* Ticks a process runs before need_resched is set */
#define SCHED_SLICE     5

extern volatile int need_resched;

void sched_init(struct process *idle);
/* Makes p READY and appends it to the run queue */
void sched_enqueue(struct process *p);
/* Switches to the next READY process (the idle one if none); current must already be
   SLEEPING/STOPPED/ZOMBIE to give up the CPU, or RUNNING to go back in the queue */
void schedule(void);
/* Second half of a context switch, also run by fork_trampoline */
void schedule_tail(void);
/* Timer tick: accounting, timeouts, alarms, time slice */
void sched_tick(struct trapframe *tf);
/* Idle loop of the boot context, never returns */
__noreturn void sched_idle(void);
/* Whether a process is waiting in the run queue */
int sched_has_ready(void);

/*
 * Puts the current process to sleep on wq (may be NULL) for at most timeout
 * ticks (0: no timeout). Returns 0 when woken, -EINTR if a signal is pending
 * (also before sleeping), -ETIMEDOUT. Callers recheck their condition in a
 * loop; conditions changed by interrupt handlers must be checked with
 * interrupts disabled (irq_save) so a wakeup can't be lost.
 */
int sleep_on(struct wait_queue *wq, uint32_t timeout);
/* Wakes every process sleeping on wq */
void wake_up(struct wait_queue *wq);
/* Wakes p if it is sleeping (signal delivery, timeouts) */
void wake_process(struct process *p);

/* Woken on any pipe or console event, poll sleeps here */
extern struct wait_queue poll_wait;

#endif
