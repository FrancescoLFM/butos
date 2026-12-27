#ifndef PROC_SIGNAL_H
#define PROC_SIGNAL_H

#include <proc/proc.h>

/* Returned by interrupted system calls: becomes -EINTR, or a restart of the
   call when no handler runs or the handler has SA_RESTART */
#define ERESTARTSYS     512

#define SIGBIT(sig)     BUTOS_SIGMASK(sig)
#define SIG_UNBLOCKABLE (SIGBIT(SIGKILL) | SIGBIT(SIGSTOP))

/* Posts sig to p (resumes it on SIGCONT/SIGKILL, wakes it if it is sleeping) */
void signal_send(struct process *p, int sig);
/* The same, with what a SA_SIGINFO handler will be told (si_signo is filled in) */
void signal_send_info(struct process *p, int sig, const siginfo_t *info);
/* To one thread instead of any of p */
void signal_send_thread(struct thread *t, int sig, const siginfo_t *info);
/* Synchronous fault of the current thread: delivered even if blocked or ignored */
void signal_force(int sig);
void signal_force_info(int sig, const siginfo_t *info);
/* Sends to every process of the group, returns -ESRCH if there is none */
int signal_pgrp(pid_t pgid, int sig);
/* kill(2) semantics: pid > 0, 0 (own group), -1 (everyone but init and self), < -1 (group) */
int signal_kill(pid_t pid, int sig);
/* Whether t has something to do that ends its sleep: an unblocked pending signal, or its own end */
int signal_pending(struct thread *t);
/* Wakes a thread for each pending signal of p that none of those awake will take */
void signal_retarget(struct process *p);
/* sigtimedwait: takes a pending signal of set away from the current thread or process, 0 if none */
int signal_dequeue(__b_sigset_t set, siginfo_t *info);
/* execve: caught signals go back to their default action */
void signal_exec_reset(struct process *p);
/* Tells the parent of p that it stopped or continued (SIGCHLD unless SA_NOCLDSTOP) */
void signal_notify_parent(struct process *p);
/* SIGCHLD to the parent of p, which exited (p->exit_status) */
void signal_child_exited(struct process *p);

/* Kernel exit path to user mode: rescheduling, signal delivery, system call restarts */
void return_to_user(struct trapframe *tf);
/* SYS_sigreturn: restores the context saved by the signal frame */
long signal_sigreturn(struct trapframe *tf);

#endif
