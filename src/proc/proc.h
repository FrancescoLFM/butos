#ifndef PROC_PROC_H
#define PROC_PROC_H

#include <include/def.h>
#include <arch/idt.h>
#include <arch/fpu.h>
#include <fs/file.h>
#include <fs/path.h>
#include <proc/cred.h>
#include <butos/signal.h>

#define KSTACK_SIZE     (16 * 1024)
#define PROC_NAME_LEN   16
#define INIT_PID        1

typedef enum {
    PROC_ALIVE,         /* what it is doing is up to its threads */
    PROC_STOPPED,       /* stopped by a signal: no thread goes back to user mode */
    PROC_ZOMBIE,        /* exited, waiting for its parent */
    PROC_DEAD,          /* reaped, freed after the next context switch */
} proc_state_t;

typedef enum {
    THREAD_RUNNING,     /* the current thread */
    THREAD_READY,       /* in the run queue */
    THREAD_SLEEPING,    /* on a wait queue or a timeout, interruptible by signals */
    THREAD_STOPPED,     /* waiting for its stopped process to continue */
    THREAD_DEAD,        /* freed after the next context switch */
} thread_state_t;

struct process;
struct thread;
struct vnode;
struct tty;

struct wait_queue {
    struct thread *head;
};

/*
 * What the scheduler runs. A process starts with one thread, whose id is that
 * of the process; the others share everything that struct process holds. Any
 * of them may be the last one, and end the process.
 */
struct thread {
    pid_t tid;                  /* from the same numbers as the process ids */
    struct process *proc;
    struct thread *next;        /* threads of the process */
    thread_state_t state;

    /* Scheduler */
    struct thread *rq_next;
    struct thread *wq_next;
    struct wait_queue *sleep_wq;
    uint32_t wake_tick;         /* 0: no timeout */
    int timed_out;
    uint32_t slice;
    uint32_t cputime;           /* ticks */

    /* Machine state */
    uint8_t *kstack;
    uint32_t kstack_top;
    uint32_t ctx_esp;
    struct trapframe *tf;       /* user registers, valid while in the kernel */
    uint8_t *fpu;               /* FXSAVE area, saved on context switch */
    uint32_t tls_base;          /* of the segment USER_TLS */
    uint32_t syscall_nr;        /* EAX on system call entry (for restarts) */
    int restart_syscall;        /* the last system call returned -ERESTARTSYS */
    int *clear_tid;             /* user address zeroed (and woken, as a futex) when it ends */

    /* Signals: those sent to this thread, faults included */
    __b_sigset_t blocked;
    __b_sigset_t pending;
    siginfo_t siginfo[BUTOS_NSIG];
    __b_sigset_t saved_mask;    /* restored after sigsuspend */
    int has_saved_mask;
    __b_sigset_t sigwait;       /* blocked signals that sigtimedwait is waiting for */

    /* Files the system call is using, which another thread may close (fs/file.c) */
    struct file **held;
    int nheld, held_max;
};

struct process {
    pid_t pid, pgid, sid;
    proc_state_t state;
    int exit_status;            /* wait status encoding (<butos/wait.h>) */

    struct process *parent;
    struct process *children;   /* first child, linked through sibling */
    struct process *sibling;
    struct process *next_all;   /* every process, see proc_list */
    struct wait_queue child_wait;   /* waitpid sleeps here */

    struct thread *threads;
    int nthreads;
    int exiting;                /* every thread has to end: exit, or a deadly signal */
    struct thread *survivor;    /* every other one has to: this one called execve */
    struct wait_queue thread_wait;  /* where it waits for them */

    struct mm *mm;
    struct cred cred;
    int nodump;                 /* holds more than its user could get (see cred.c) */

    /* Files */
    struct fdtable fds;
    struct vnode *cwd;          /* working directory (referenced), NULL: the root */
    mode_t umask;
    struct tty *ctty;           /* controlling terminal of its session, NULL if none */

    /* Signals: those sent to the process, any thread that doesn't block them gets them */
    struct butos_sigaction sigactions[BUTOS_NSIG];
    __b_sigset_t pending;
    siginfo_t siginfo[BUTOS_NSIG];  /* of the pending signals */
    uint32_t alarm_tick;        /* 0: no alarm */
    uint32_t alarm_interval;    /* ticks after which it fires again (setitimer), 0: once */
    int stop_report;            /* stopped by this signal, not reported to waitpid yet */
    int cont_report;            /* continued, not reported yet */

    /* Accounting, in ticks */
    uint32_t utime, stime, cutime, cstime;
    uint32_t start_tick;

    /* For /proc: basename of the program and the argument strings ('\0' separated) */
    char name[PROC_NAME_LEN];
    char *cmdline;
    size_t cmdline_len;
};

/* The running thread and its process */
extern struct thread *current_thread;
extern struct process *current;
/* Every live process (zombies included), linked through next_all */
extern struct process *proc_list;
/* The kernel threads, each in a process without a number that only the scheduler knows of */
extern struct process *kthread_list;

/* Creates the idle process from the boot context */
void proc_init(void);
/* Starts pid 1 from path (panics on failure) */
void proc_start_init(const char *path);
struct process *proc_find(pid_t pid);
struct process *proc_init_process(void);
size_t proc_count(void);

/* Runs fn(arg), which must not return, in a thread that never goes to user mode: for work
   that has to sleep without a process asking for it. Interrupts enabled */
void kthread_create(const char *name, void (*fn)(void *), void *arg);

/* fork: new child of the current process returning 0 to user mode, returns its pid or -errno */
pid_t proc_fork(void);
/* Terminates the current process with a wait status: its other threads end as soon as they can */
__noreturn void proc_exit(int status);
/* Ends the current thread, and the process with status 0 if it is the last one */
__noreturn void thread_exit(void);
/* New thread of the current process that starts at entry on the stack sp: its id or -errno.
   *utid (may be NULL) is set to it, and cleared when the thread ends */
pid_t thread_create(uintptr_t entry, uintptr_t sp, uintptr_t tls, int *utid);
/* Thread of the current process, NULL if there is none with that id */
struct thread *thread_find(pid_t tid);
/* The thread must not go back to user mode */
int thread_doomed(const struct thread *t);
/* execve: ends the other threads; -EINTR if the current one has to end instead */
int proc_single_thread(void);
/* Segment of the thread local storage of the current thread, on an address of its choice */
void thread_set_tls(uintptr_t base);
void thread_free(struct thread *t);
/* Frees a reaped zombie */
void proc_free(struct process *p);
/* waitpid/wait4 backend */
pid_t proc_wait(pid_t pid, int *status, int options, uint32_t *utime, uint32_t *stime);

/* Process group / session helpers */
int proc_setpgid(pid_t pid, pid_t pgid);
pid_t proc_setsid(void);
int proc_pgrp_exists(pid_t pgid);

/* Sets the name and command line shown by /proc */
void proc_set_cmdline(struct process *p, int argc, char *const argv[]);

#endif
