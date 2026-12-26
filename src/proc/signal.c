#include <proc/signal.h>
#include <proc/sched.h>
#include <arch/cpu.h>
#include <arch/uaccess.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/syscall.h>

#define SIGFRAME_MAGIC  0x5167F4A3u

enum sig_default { SIG_TERM, SIG_CORE, SIG_IGNORE, SIG_STOP };

/*
 * Frame pushed on the user stack to run a handler. The handler is entered
 * with ESP pointing to ret and returns to it: the restorer (sa_restorer, or
 * retcode copied in the frame) issues SYS_sigreturn. sigreturn finds the
 * frame 4 bytes below the user ESP (8 if the restorer popped a word first).
 */
struct sigframe {
    uint32_t ret;
    uint32_t sig;
    uint32_t magic;
    uint32_t oldmask;
    uint32_t eax, ebx, ecx, edx, esi, edi, ebp, esp, eip, eflags;
    uint8_t retcode[8];
    uint8_t fpu[FPU_STATE_SIZE];
};

static enum sig_default sig_default_action(int sig)
{
    switch (sig) {
    case SIGCHLD: case SIGCONT: case SIGURG: case SIGWINCH:
        return SIG_IGNORE;
    case SIGSTOP: case SIGTSTP: case SIGTTIN: case SIGTTOU:
        return SIG_STOP;
    case SIGQUIT: case SIGILL: case SIGTRAP: case SIGABRT: case SIGBUS:
    case SIGFPE: case SIGSEGV: case SIGXCPU: case SIGXFSZ: case SIGSYS:
        return SIG_CORE;
    default:
        return SIG_TERM;
    }
}

static int sig_is_stop(int sig)
{
    return sig_default_action(sig) == SIG_STOP;
}

int signal_pending(struct process *p)
{
    return (p->pending & ~p->blocked) != 0;
}

void signal_notify_parent(struct process *p)
{
    struct process *parent = p->parent;

    if (parent == NULL)
        return;
    if (!(parent->sigactions[SIGCHLD].sa_flags & SA_NOCLDSTOP))
        signal_send(parent, SIGCHLD);
    wake_up(&parent->child_wait);
}

void signal_send(struct process *p, int sig)
{
    struct butos_sigaction *act;
    uint32_t flags;

    if (sig <= 0 || sig >= BUTOS_NSIG || p->state == PROC_ZOMBIE || p->state == PROC_DEAD)
        return;
    flags = irq_save();

    if (sig == SIGKILL || sig == SIGCONT) {
        p->pending &= ~(SIGBIT(SIGSTOP) | SIGBIT(SIGTSTP) | SIGBIT(SIGTTIN) | SIGBIT(SIGTTOU));
        if (p->state == PROC_STOPPED) {
            p->stop_report = 0;
            sched_enqueue(p);
            if (sig == SIGCONT) {
                p->cont_report = 1;
                signal_notify_parent(p);
            }
        }
    } else if (sig_is_stop(sig)) {
        p->pending &= ~SIGBIT(SIGCONT);
    }

    act = &p->sigactions[sig];
    if (sig != SIGKILL && sig != SIGSTOP &&
        (act->sa_handler == BUTOS_SIG_IGN ||
         (act->sa_handler == BUTOS_SIG_DFL && sig_default_action(sig) == SIG_IGNORE))) {
        irq_restore(flags);
        return;
    }

    p->pending |= SIGBIT(sig);
    if (signal_pending(p) && p->state == PROC_SLEEPING)
        wake_process(p);
    irq_restore(flags);
}

void signal_force(struct process *p, int sig)
{
    struct butos_sigaction *act = &p->sigactions[sig];

    if ((p->blocked & SIGBIT(sig)) || act->sa_handler == BUTOS_SIG_IGN) {
        p->blocked &= ~SIGBIT(sig);
        act->sa_handler = BUTOS_SIG_DFL;
    }
    signal_send(p, sig);
}

/* Like Linux, init only gets the signals it catches when they come from user space */
static int init_protected(struct process *p, int sig)
{
    return p->pid == INIT_PID && sig > 0 &&
           (sig == SIGKILL || sig == SIGSTOP ||
            p->sigactions[sig].sa_handler == BUTOS_SIG_DFL);
}

/* Whether the running process may signal p */
static int may_signal(const struct process *p, int sig)
{
    const struct cred *c = &current->cred, *t = &p->cred;

    return is_root() || c->euid == t->uid || c->euid == t->suid || c->uid == t->uid || c->uid == t->suid ||
           (sig == SIGCONT && p->sid == current->sid);
}

int signal_pgrp(pid_t pgid, int sig)
{
    int found = 0;

    for (struct process *p = proc_list; p != NULL; p = p->next_all) {
        if (p->pgid != pgid || p->state == PROC_ZOMBIE)
            continue;
        found = 1;
        if (sig && !init_protected(p, sig))
            signal_send(p, sig);
    }

    return found ? 0 : -ESRCH;
}

/* kill: many processes are an error only if none of them could be signaled */
int signal_kill(pid_t pid, int sig)
{
    struct process *p;
    pid_t pgid = pid == 0 ? current->pgid : -pid;
    int found = 0, denied = 0;

    if (sig < 0 || sig >= BUTOS_NSIG)
        return -EINVAL;
    if (pid > 0) {
        p = proc_find(pid);
        if (p == NULL)
            return -ESRCH;
        if (!may_signal(p, sig))
            return -EPERM;
        if (sig && !init_protected(p, sig))
            signal_send(p, sig);
        return 0;
    }

    for (p = proc_list; p != NULL; p = p->next_all) {
        if (p->state == PROC_ZOMBIE)
            continue;
        if (pid == -1 ? p->pid == INIT_PID || p == current : p->pgid != pgid)
            continue;
        if (!may_signal(p, sig)) {
            denied = 1;
            continue;
        }
        found = 1;
        if (sig && !init_protected(p, sig))
            signal_send(p, sig);
    }

    return found ? 0 : denied ? -EPERM : -ESRCH;
}

void signal_exec_reset(struct process *p)
{
    for (int sig = 1; sig < BUTOS_NSIG; sig++) {
        struct butos_sigaction *act = &p->sigactions[sig];

        if (act->sa_handler != BUTOS_SIG_IGN)
            memset(act, 0, sizeof(*act));
        act->sa_flags &= ~SA_RESTORER;
        act->sa_restorer = NULL;
    }
    p->has_saved_mask = 0;
}

static int setup_frame(struct trapframe *tf, int sig, struct butos_sigaction *act, __b_sigset_t oldmask)
{
    struct sigframe frame;
    uint32_t sp;

    memset(&frame, 0, sizeof(frame));
    frame.sig = (uint32_t) sig;
    frame.magic = SIGFRAME_MAGIC;
    frame.oldmask = oldmask;
    frame.eax = tf->eax;
    frame.ebx = tf->ebx;
    frame.ecx = tf->ecx;
    frame.edx = tf->edx;
    frame.esi = tf->esi;
    frame.edi = tf->edi;
    frame.ebp = tf->ebp;
    frame.esp = tf->useresp;
    frame.eip = tf->eip;
    frame.eflags = tf->eflags;
    fpu_save(current->fpu);
    memcpy(frame.fpu, current->fpu, FPU_STATE_SIZE);

    /* ESP + 4 is 16-byte aligned at the handler entry, as after a call */
    sp = ((tf->useresp - sizeof(frame) - 128) & ~15u) - 4;
    /* mov $SYS_sigreturn, %eax; int $0x80 */
    frame.retcode[0] = 0xB8;
    frame.retcode[1] = SYS_sigreturn;
    frame.retcode[5] = 0xCD;
    frame.retcode[6] = 0x80;
    if (act->sa_flags & SA_RESTORER)
        frame.ret = (uint32_t) act->sa_restorer;
    else
        frame.ret = sp + __builtin_offsetof(struct sigframe, retcode);

    if (copy_to_user((void *) sp, &frame, sizeof(frame)))
        return -1;

    tf->useresp = sp;
    tf->eip = (uint32_t) act->sa_handler;
    tf->eax = (uint32_t) sig;
    tf->edx = 0;
    tf->ecx = 0;
    /* Single-step must not follow into the handler */
    tf->eflags &= ~0x100u;

    return 0;
}

/* Delivers the lowest pending signal: returns 1 if a handler frame was set up */
static int do_signal(struct trapframe *tf)
{
    struct process *p = current;
    struct butos_sigaction *act;
    __b_sigset_t deliverable = p->pending & ~p->blocked;
    __b_sigset_t oldmask;
    int sig;

    for (sig = 1; sig < BUTOS_NSIG && !(deliverable & SIGBIT(sig)); sig++)
        ;
    if (sig >= BUTOS_NSIG)
        return 0;
    p->pending &= ~SIGBIT(sig);
    act = &p->sigactions[sig];

    if (act->sa_handler == BUTOS_SIG_IGN && sig != SIGKILL && sig != SIGSTOP)
        return 0;
    if (act->sa_handler == BUTOS_SIG_DFL || sig == SIGKILL || sig == SIGSTOP) {
        switch (sig_default_action(sig)) {
        case SIG_IGNORE:
            return 0;
        case SIG_STOP:
            p->state = PROC_STOPPED;
            p->stop_report = sig;
            p->cont_report = 0;
            signal_notify_parent(p);
            schedule();
            return 0;
        case SIG_CORE:
            proc_exit(sig | 0x80);
        case SIG_TERM:
        default:
            proc_exit(sig);
        }
    }

    if (p->restart_syscall) {
        p->restart_syscall = 0;
        if (act->sa_flags & SA_RESTART) {
            tf->eax = p->syscall_nr;
            tf->eip -= 2;
        } else {
            tf->eax = (uint32_t) -EINTR;
        }
    }
    oldmask = p->has_saved_mask ? p->saved_mask : p->blocked;
    p->has_saved_mask = 0;

    if (setup_frame(tf, sig, act, oldmask)) {
        /* The stack is unusable: the process can't handle anything */
        proc_exit(SIGSEGV | 0x80);
    }

    p->blocked |= act->sa_mask;
    if (!(act->sa_flags & SA_NODEFER))
        p->blocked |= SIGBIT(sig);
    p->blocked &= ~SIG_UNBLOCKABLE;
    if (act->sa_flags & SA_RESETHAND) {
        act->sa_handler = BUTOS_SIG_DFL;
        act->sa_flags &= ~SA_RESETHAND;
    }

    return 1;
}

void return_to_user(struct trapframe *tf)
{
    struct process *p = current;

    for (;;) {
        if (need_resched)
            schedule();
        if (!signal_pending(p))
            break;
        if (do_signal(tf))
            break;
    }

    /* Interrupted without running a handler: the call starts over */
    if (p->restart_syscall) {
        p->restart_syscall = 0;
        tf->eax = p->syscall_nr;
        tf->eip -= 2;
    }
    if (p->has_saved_mask) {
        p->blocked = p->saved_mask;
        p->has_saved_mask = 0;
    }
    irq_disable();
}

long signal_sigreturn(struct trapframe *tf)
{
    struct sigframe frame;
    uint32_t addr = tf->useresp - 4;

    if (copy_from_user(&frame, (void *) addr, sizeof(frame)) || frame.magic != SIGFRAME_MAGIC) {
        addr -= 4;
        if (copy_from_user(&frame, (void *) addr, sizeof(frame)) || frame.magic != SIGFRAME_MAGIC) {
            signal_force(current, SIGSEGV);
            return (long) tf->eax;
        }
    }

    tf->eax = frame.eax;
    tf->ebx = frame.ebx;
    tf->ecx = frame.ecx;
    tf->edx = frame.edx;
    tf->esi = frame.esi;
    tf->edi = frame.edi;
    tf->ebp = frame.ebp;
    tf->useresp = frame.esp;
    tf->eip = frame.eip;
    tf->eflags = (tf->eflags & ~EFLAGS_USER) | (frame.eflags & EFLAGS_USER) | EFLAGS_IF;
    current->blocked = frame.oldmask & ~SIG_UNBLOCKABLE;

    memcpy(current->fpu, frame.fpu, FPU_STATE_SIZE);
    fpu_sanitize(current->fpu);
    fpu_restore(current->fpu);

    return (long) frame.eax;
}
