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
/* Synchronous fault of p: delivered even if blocked or ignored */
void signal_force(struct process *p, int sig);
/* Sends to every process of the group, returns -ESRCH if there is none */
int signal_pgrp(pid_t pgid, int sig);
/* kill(2) semantics: pid > 0, 0 (own group), -1 (everyone but init and self), < -1 (group) */
int signal_kill(pid_t pid, int sig);
/* Whether p has an unblocked pending signal */
int signal_pending(struct process *p);
/* execve: caught signals go back to their default action */
void signal_exec_reset(struct process *p);
/* Tells the parent of p that it stopped or continued (SIGCHLD unless SA_NOCLDSTOP) */
void signal_notify_parent(struct process *p);

/* Kernel exit path to user mode: rescheduling, signal delivery, system call restarts */
void return_to_user(struct trapframe *tf);
/* SYS_sigreturn: restores the context saved by the signal frame */
long signal_sigreturn(struct trapframe *tf);

#endif
