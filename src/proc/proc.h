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
    PROC_RUNNING,       /* the current process */
    PROC_READY,         /* in the run queue */
    PROC_SLEEPING,      /* on a wait queue or a timeout, interruptible by signals */
    PROC_STOPPED,       /* stopped by a signal */
    PROC_ZOMBIE,        /* exited, waiting for its parent */
    PROC_DEAD,          /* reaped, freed after the next context switch */
} proc_state_t;

struct process;
struct vnode;
struct tty;

struct wait_queue {
    struct process *head;
};

struct process {
    pid_t pid, pgid, sid;
    proc_state_t state;
    int exit_status;            /* wait status encoding (<butos/wait.h>) */

    struct process *parent;
    struct process *children;   /* first child, linked through sibling */
    struct process *sibling;
    struct process *next_all;   /* every process, see proc_list */

    /* Scheduler */
    struct process *rq_next;
    struct process *wq_next;
    struct wait_queue *sleep_wq;
    uint32_t wake_tick;         /* 0: no timeout */
    int timed_out;
    struct wait_queue child_wait;   /* waitpid sleeps here */

    /* Machine state */
    struct mm *mm;
    uint8_t *kstack;
    uint32_t kstack_top;
    uint32_t ctx_esp;
    struct trapframe *tf;       /* user registers, valid while in the kernel */
    uint8_t *fpu;               /* FXSAVE area, saved on context switch */
    uint32_t syscall_nr;        /* EAX on system call entry (for restarts) */
    int restart_syscall;        /* the last system call returned -ERESTARTSYS */

    struct cred cred;
    int nodump;                 /* holds more than its user could get (see cred.c) */

    /* Files */
    struct fdtable fds;
    struct vnode *cwd;          /* working directory (referenced), NULL: the root */
    mode_t umask;
    struct tty *ctty;           /* controlling terminal of its session, NULL if none */

    /* Signals */
    struct butos_sigaction sigactions[BUTOS_NSIG];
    __b_sigset_t blocked;
    __b_sigset_t pending;
    __b_sigset_t saved_mask;    /* restored after sigsuspend */
    int has_saved_mask;
    uint32_t alarm_tick;        /* 0: no alarm */
    int stop_report;            /* stopped by this signal, not reported to waitpid yet */
    int cont_report;            /* continued, not reported yet */

    /* Accounting, in ticks */
    uint32_t utime, stime, cutime, cstime;
    uint32_t start_tick;
    uint32_t slice;

    /* For /proc: basename of the program and the argument strings ('\0' separated) */
    char name[PROC_NAME_LEN];
    char *cmdline;
    size_t cmdline_len;
};

extern struct process *current;
/* Every live process (zombies included), linked through next_all */
extern struct process *proc_list;

/* Creates the idle process from the boot context */
void proc_init(void);
/* Starts pid 1 from path (panics on failure) */
void proc_start_init(const char *path);
struct process *proc_find(pid_t pid);
struct process *proc_init_process(void);
size_t proc_count(void);

/* fork: new child of the current process returning 0 to user mode, returns its pid or -errno */
pid_t proc_fork(void);
/* Terminates the current process with a wait status */
__noreturn void proc_exit(int status);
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
