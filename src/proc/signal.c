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
    uint32_t info_ptr;          /* arguments of a SA_SIGINFO handler */
    uint32_t context_ptr;
    uint32_t magic;
    struct butos_sigcontext context;
    siginfo_t info;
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

/* Signals that t doesn't want */
static __b_sigset_t unwanted(const struct thread *t)
{
    return t->blocked & ~t->sigwait;
}

static __b_sigset_t deliverable(const struct thread *t)
{
    return (t->pending | t->proc->pending) & ~t->blocked;
}

int signal_pending(struct thread *t)
{
    return ((t->pending | t->proc->pending) & ~unwanted(t)) != 0 || thread_doomed(t);
}

/* The process got sig: wakes a thread that can take it, unless one is already awake */
static void wake_for(struct process *p, int sig)
{
    struct thread *asleep = NULL;

    for (struct thread *t = p->threads; t != NULL; t = t->next) {
        if (unwanted(t) & SIGBIT(sig))
            continue;
        if (t->state != THREAD_SLEEPING)
            return;
        if (asleep == NULL)
            asleep = t;
    }
    if (asleep != NULL)
        wake_thread(asleep);
}

void signal_retarget(struct process *p)
{
    for (int sig = 1; p->pending >> (sig - 1) && sig < BUTOS_NSIG; sig++)
        if (p->pending & SIGBIT(sig))
            wake_for(p, sig);
}

void signal_notify_parent(struct process *p)
{
    struct process *parent = p->parent;

    if (parent == NULL)
        return;
    if (!(parent->sigactions[SIGCHLD].sa_flags & SA_NOCLDSTOP)) {
        siginfo_t info = { .si_pid = p->pid, .si_uid = p->cred.uid };

        info.si_code = p->stop_report ? CLD_STOPPED : CLD_CONTINUED;
        info.si_status = p->stop_report ? p->stop_report : SIGCONT;
        signal_send_info(parent, SIGCHLD, &info);
    }
    wake_up(&parent->child_wait);
}

void signal_child_exited(struct process *p)
{
    siginfo_t info = { .si_pid = p->pid, .si_uid = p->cred.uid };
    int sig = p->exit_status & 0x7F;

    info.si_code = sig == 0 ? CLD_EXITED : (p->exit_status & 0x80) ? CLD_DUMPED : CLD_KILLED;
    info.si_status = sig ? sig : (p->exit_status >> 8) & 0xFF;
    signal_send_info(p->parent, SIGCHLD, &info);
}

void signal_send(struct process *p, int sig)
{
    siginfo_t info = { .si_code = SI_KERNEL };

    signal_send_info(p, sig, &info);
}

/* From the running process, with kill */
static void signal_send_user(struct process *p, int sig)
{
    siginfo_t info = { .si_code = SI_USER, .si_pid = current->pid, .si_uid = current->cred.uid };

    signal_send_info(p, sig, &info);
}

static void clear_pending(struct process *p, __b_sigset_t set)
{
    p->pending &= ~set;
    for (struct thread *t = p->threads; t != NULL; t = t->next)
        t->pending &= ~set;
}

static int blocked_by_all(const struct process *p, int sig)
{
    for (struct thread *t = p->threads; t != NULL; t = t->next)
        if (!(t->blocked & SIGBIT(sig)))
            return 0;

    return 1;
}

/* To t, or to any thread of p if it is NULL */
static void post(struct process *p, struct thread *t, int sig, const siginfo_t *info)
{
    struct butos_sigaction *act;
    uint32_t flags;

    if (sig <= 0 || sig >= BUTOS_NSIG || p->state == PROC_ZOMBIE || p->state == PROC_DEAD)
        return;
    flags = irq_save();

    if (sig == SIGKILL || sig == SIGCONT) {
        clear_pending(p, SIGBIT(SIGSTOP) | SIGBIT(SIGTSTP) | SIGBIT(SIGTTIN) | SIGBIT(SIGTTOU));
        if (p->state == PROC_STOPPED) {
            p->state = PROC_ALIVE;
            p->stop_report = 0;
            for (struct thread *q = p->threads; q != NULL; q = q->next)
                if (q->state == THREAD_STOPPED)
                    sched_enqueue(q);
            if (sig == SIGCONT) {
                p->cont_report = 1;
                signal_notify_parent(p);
            }
        }
    } else if (sig_is_stop(sig)) {
        clear_pending(p, SIGBIT(SIGCONT));
    }

    /* An ignored signal is lost, but if it is blocked someone may be about to wait for it */
    act = &p->sigactions[sig];
    if (sig != SIGKILL && sig != SIGSTOP &&
        (act->sa_handler == BUTOS_SIG_IGN ||
         (act->sa_handler == BUTOS_SIG_DFL && sig_default_action(sig) == SIG_IGNORE)) &&
        !(t != NULL ? t->blocked & SIGBIT(sig) : (__b_sigset_t) blocked_by_all(p, sig))) {
        irq_restore(flags);
        return;
    }

    if (t != NULL) {
        if (!(t->pending & SIGBIT(sig))) {
            t->siginfo[sig] = *info;
            t->siginfo[sig].si_signo = sig;
        }
        t->pending |= SIGBIT(sig);
        if (signal_pending(t))
            wake_thread(t);
    } else {
        if (!(p->pending & SIGBIT(sig))) {
            p->siginfo[sig] = *info;
            p->siginfo[sig].si_signo = sig;
        }
        p->pending |= SIGBIT(sig);
        wake_for(p, sig);
    }
    irq_restore(flags);
}

void signal_send_info(struct process *p, int sig, const siginfo_t *info)
{
    post(p, NULL, sig, info);
}

void signal_send_thread(struct thread *t, int sig, const siginfo_t *info)
{
    post(t->proc, t, sig, info);
}

void signal_force(int sig)
{
    siginfo_t info = { .si_code = SI_KERNEL };

    signal_force_info(sig, &info);
}

void signal_force_info(int sig, const siginfo_t *info)
{
    struct thread *t = current_thread;
    struct butos_sigaction *act = &current->sigactions[sig];

    if ((t->blocked & SIGBIT(sig)) || act->sa_handler == BUTOS_SIG_IGN) {
        t->blocked &= ~SIGBIT(sig);
        act->sa_handler = BUTOS_SIG_DFL;
    }
    signal_send_thread(t, sig, info);
}

int signal_dequeue(__b_sigset_t set, siginfo_t *info)
{
    struct thread *t = current_thread;
    struct process *p = current;
    uint32_t flags = irq_save();
    int sig;

    set &= t->pending | p->pending;
    for (sig = 1; sig < BUTOS_NSIG && !(set & SIGBIT(sig)); sig++)
        ;
    if (sig >= BUTOS_NSIG) {
        sig = 0;
    } else if (t->pending & SIGBIT(sig)) {
        t->pending &= ~SIGBIT(sig);
        *info = t->siginfo[sig];
    } else {
        p->pending &= ~SIGBIT(sig);
        *info = p->siginfo[sig];
    }
    irq_restore(flags);

    return sig;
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
            signal_send_user(p, sig);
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
            signal_send_user(p, sig);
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
            signal_send_user(p, sig);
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
    current_thread->has_saved_mask = 0;
}

static int setup_frame(struct trapframe *tf, int sig, const siginfo_t *info, struct butos_sigaction *act,
                       __b_sigset_t oldmask)
{
    struct sigframe frame;
    struct butos_sigcontext *context = &frame.context;
    uint32_t sp;

    memset(&frame, 0, sizeof(frame));
    frame.sig = (uint32_t) sig;
    frame.magic = SIGFRAME_MAGIC;
    context->oldmask = oldmask;
    context->eax = tf->eax;
    context->ebx = tf->ebx;
    context->ecx = tf->ecx;
    context->edx = tf->edx;
    context->esi = tf->esi;
    context->edi = tf->edi;
    context->ebp = tf->ebp;
    context->esp = tf->useresp;
    context->eip = tf->eip;
    context->eflags = tf->eflags;
    fpu_save(current_thread->fpu);
    memcpy(frame.fpu, current_thread->fpu, FPU_STATE_SIZE);

    /* ESP + 4 is 16-byte aligned at the handler entry, as after a call */
    sp = ((tf->useresp - sizeof(frame) - 128) & ~15u) - 4;
    frame.info = *info;
    frame.info_ptr = sp + __builtin_offsetof(struct sigframe, info);
    frame.context_ptr = sp + __builtin_offsetof(struct sigframe, context);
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
    tf->edx = frame.info_ptr;
    tf->ecx = frame.context_ptr;
    /* Single-step must not follow into the handler */
    tf->eflags &= ~0x100u;

    return 0;
}

/* Delivers the lowest pending signal: returns 1 if a handler frame was set up */
static int do_signal(struct trapframe *tf)
{
    struct process *p = current;
    struct thread *t = current_thread;
    struct butos_sigaction *act;
    __b_sigset_t oldmask;
    siginfo_t info;
    int sig = signal_dequeue(~t->blocked, &info);

    if (sig == 0)
        return 0;
    act = &p->sigactions[sig];

    if (act->sa_handler == BUTOS_SIG_IGN && sig != SIGKILL && sig != SIGSTOP)
        return 0;
    if (act->sa_handler == BUTOS_SIG_DFL || sig == SIGKILL || sig == SIGSTOP) {
        switch (sig_default_action(sig)) {
        case SIG_IGNORE:
            return 0;
        case SIG_STOP:
            /* This thread and the others stop in return_to_user */
            p->state = PROC_STOPPED;
            p->stop_report = sig;
            p->cont_report = 0;
            signal_notify_parent(p);
            return 0;
        case SIG_CORE:
            proc_exit(sig | 0x80);
        case SIG_TERM:
        default:
            proc_exit(sig);
        }
    }

    if (t->restart_syscall) {
        t->restart_syscall = 0;
        if (act->sa_flags & SA_RESTART) {
            tf->eax = t->syscall_nr;
            tf->eip -= 2;
        } else {
            tf->eax = (uint32_t) -EINTR;
        }
    }
    oldmask = t->has_saved_mask ? t->saved_mask : t->blocked;
    t->has_saved_mask = 0;

    if (setup_frame(tf, sig, &info, act, oldmask)) {
        /* The stack is unusable: the process can't handle anything */
        proc_exit(SIGSEGV | 0x80);
    }

    t->blocked |= act->sa_mask;
    if (!(act->sa_flags & SA_NODEFER))
        t->blocked |= SIGBIT(sig);
    t->blocked &= ~SIG_UNBLOCKABLE;
    if (act->sa_flags & SA_RESETHAND) {
        act->sa_handler = BUTOS_SIG_DFL;
        act->sa_flags &= ~SA_RESETHAND;
    }

    return 1;
}

void return_to_user(struct trapframe *tf)
{
    struct process *p = current;
    struct thread *t = current_thread;

    for (;;) {
        if (need_resched)
            schedule();
        if (thread_doomed(t))
            thread_exit();
        irq_disable();
        if (p->state == PROC_STOPPED) {
            t->state = THREAD_STOPPED;
            schedule();
            continue;
        }
        irq_enable();
        if (deliverable(t) == 0)
            break;
        if (do_signal(tf))
            break;
    }

    /* Interrupted without running a handler: the call starts over */
    if (t->restart_syscall) {
        t->restart_syscall = 0;
        tf->eax = t->syscall_nr;
        tf->eip -= 2;
    }
    if (t->has_saved_mask) {
        t->blocked = t->saved_mask;
        t->has_saved_mask = 0;
    }
    irq_disable();
    /* What is still pending is blocked here, but maybe not in a sleeping thread */
    if (p->pending && p->nthreads > 1)
        signal_retarget(p);
}

long signal_sigreturn(struct trapframe *tf)
{
    struct sigframe frame;
    uint32_t addr = tf->useresp - 4;

    if (copy_from_user(&frame, (void *) addr, sizeof(frame)) || frame.magic != SIGFRAME_MAGIC) {
        addr -= 4;
        if (copy_from_user(&frame, (void *) addr, sizeof(frame)) || frame.magic != SIGFRAME_MAGIC) {
            signal_force(SIGSEGV);
            return (long) tf->eax;
        }
    }

    tf->eax = frame.context.eax;
    tf->ebx = frame.context.ebx;
    tf->ecx = frame.context.ecx;
    tf->edx = frame.context.edx;
    tf->esi = frame.context.esi;
    tf->edi = frame.context.edi;
    tf->ebp = frame.context.ebp;
    tf->useresp = frame.context.esp;
    tf->eip = frame.context.eip;
    tf->eflags = (tf->eflags & ~EFLAGS_USER) | (frame.context.eflags & EFLAGS_USER) | EFLAGS_IF;
    current_thread->blocked = frame.context.oldmask & ~SIG_UNBLOCKABLE;

    memcpy(current_thread->fpu, frame.fpu, FPU_STATE_SIZE);
    fpu_sanitize(current_thread->fpu);
    fpu_restore(current_thread->fpu);

    return (long) frame.context.eax;
}
