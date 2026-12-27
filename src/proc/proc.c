#include <proc/proc.h>
#include <proc/sched.h>
#include <proc/signal.h>
#include <proc/exec.h>
#include <proc/futex.h>
#include <arch/cpu.h>
#include <arch/gdt.h>
#include <arch/panic.h>
#include <arch/uaccess.h>
#include <arch/pit.h>
#include <mm/kheap.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <fs/vfs.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/wait.h>

#define PID_MAX     32768

extern void fork_trampoline(void);

struct process *current;
struct thread *current_thread;
struct process *proc_list;
struct process *kthread_list;

static struct process idle_process;
static struct thread idle_thread;
static uint8_t idle_fpu[FPU_STATE_SIZE] __aligned(16);
static pid_t next_pid = 1;

void proc_init(void)
{
    memset(&idle_process, 0, sizeof(idle_process));
    idle_process.state = PROC_ALIVE;
    idle_thread.state = THREAD_RUNNING;
    idle_thread.proc = &idle_process;
    idle_thread.fpu = idle_fpu;
    fpu_init_state(idle_fpu);
    strcpy(idle_process.name, "idle");
    current = &idle_process;
    current_thread = &idle_thread;
    proc_list = NULL;
    sched_init(&idle_thread);
}

struct process *proc_find(pid_t pid)
{
    for (struct process *p = proc_list; p != NULL; p = p->next_all)
        if (p->pid == pid && p->state != PROC_DEAD)
            return p;

    return NULL;
}

struct process *proc_init_process(void)
{
    return proc_find(INIT_PID);
}

size_t proc_count(void)
{
    size_t n = 0;

    for (struct process *p = proc_list; p != NULL; p = p->next_all)
        n++;

    return n;
}

static int id_used(pid_t id)
{
    for (struct process *p = proc_list; p != NULL; p = p->next_all) {
        if (p->pid == id)
            return 1;
        for (struct thread *t = p->threads; t != NULL; t = t->next)
            if (t->tid == id)
                return 1;
    }

    return 0;
}

/* For processes and threads */
static pid_t pid_alloc(void)
{
    for (int tries = 0; tries < PID_MAX; tries++) {
        pid_t pid = next_pid++;

        if (next_pid >= PID_MAX)
            next_pid = 2;
        if (!id_used(pid))
            return pid;
    }

    return -1;
}

/* New thread at the end of the list of p */
static struct thread *thread_alloc(struct process *p, pid_t tid)
{
    struct thread *t = kcalloc(1, sizeof(*t)), **tail;
    uintptr_t stack;

    if (t == NULL)
        return NULL;
    stack = pmm_alloc_contig(KSTACK_SIZE / PAGE_SIZE);
    t->fpu = aligned_kalloc(16, FPU_STATE_SIZE);
    if (stack == 0 || t->fpu == NULL) {
        if (stack)
            pmm_free_contig(stack, KSTACK_SIZE / PAGE_SIZE);
        kfree(t->fpu);
        kfree(t);
        return NULL;
    }
    t->kstack = phys_to_virt(stack);
    /*
     * Besides what the frames held before, this clears them of code: QEMU
     * goes on trapping the writes to a page as long as something it translated
     * from there is left, and a stack above old code makes system calls 50
     * times slower.
     */
    memset(t->kstack, 0, KSTACK_SIZE);
    t->kstack_top = (uint32_t) t->kstack + KSTACK_SIZE;
    t->tf = (struct trapframe *) (t->kstack_top - sizeof(struct trapframe));
    t->state = THREAD_SLEEPING;
    t->tid = tid;
    t->proc = p;
    for (tail = &p->threads; *tail != NULL; tail = &(*tail)->next)
        ;
    *tail = t;
    p->nthreads++;

    return t;
}

void thread_free(struct thread *t)
{
    pmm_free_contig(virt_to_phys(t->kstack), KSTACK_SIZE / PAGE_SIZE);
    kfree(t->held);
    kfree(t->fpu);
    kfree(t);
}

/* Process with one thread, not ready to run */
static struct process *proc_alloc(void)
{
    struct process *p = kcalloc(1, sizeof(*p));

    if (p == NULL)
        return NULL;
    p->pid = pid_alloc();
    if (p->pid < 0 || thread_alloc(p, p->pid) == NULL) {
        kfree(p);
        return NULL;
    }
    p->start_tick = ticks;
    p->umask = 022;

    p->next_all = proc_list;
    proc_list = p;

    return p;
}

/* The first switch to t returns into fork_trampoline, which irets through t->tf */
static void thread_setup_context(struct thread *t)
{
    uint32_t *sp = (uint32_t *) t->tf;

    *--sp = (uint32_t) fork_trampoline;
    *--sp = 0;  /* ebp */
    *--sp = 0;  /* ebx */
    *--sp = 0;  /* esi */
    *--sp = 0;  /* edi */
    t->ctx_esp = (uint32_t) sp;
}

static void proc_link_child(struct process *parent, struct process *child)
{
    child->parent = parent;
    child->sibling = parent->children;
    parent->children = child;
}

static void proc_unlink_child(struct process *child)
{
    struct process **link;

    if (child->parent == NULL)
        return;
    for (link = &child->parent->children; *link != NULL; link = &(*link)->sibling) {
        if (*link == child) {
            *link = child->sibling;
            break;
        }
    }
    child->sibling = NULL;
}

void proc_free(struct process *p)
{
    struct process **link;

    for (link = &proc_list; *link != NULL; link = &(*link)->next_all) {
        if (*link == p) {
            *link = p->next_all;
            break;
        }
    }
    if (p->threads != NULL)
        thread_free(p->threads);
    kfree(p->cmdline);
    kfree(p);
}

void proc_set_cmdline(struct process *p, int argc, char *const argv[])
{
    size_t len = 0;
    const char *base;
    char *buf;

    for (int i = 0; i < argc; i++)
        len += strlen(argv[i]) + 1;
    buf = kalloc(len ? len : 1);
    if (buf != NULL) {
        len = 0;
        for (int i = 0; i < argc; i++) {
            size_t n = strlen(argv[i]) + 1;
            memcpy(buf + len, argv[i], n);
            len += n;
        }
        kfree(p->cmdline);
        p->cmdline = buf;
        p->cmdline_len = len;
    }

    base = argc > 0 ? argv[0] : "?";
    if (strrchr(base, '/') != NULL)
        base = strrchr(base, '/') + 1;
    strncpy(p->name, base, PROC_NAME_LEN - 1);
    p->name[PROC_NAME_LEN - 1] = '\0';
}

void proc_start_init(const char *path)
{
    char *argv[] = { (char *) path, NULL };
    char *envp[] = { "PATH=/bin:/usr/bin:/sbin", "HOME=/root", "TERM=vt100", NULL };
    struct process *p = proc_alloc();
    int err;

    if (p == NULL || p->pid != INIT_PID)
        panic("can't allocate the init process");
    p->pgid = p->sid = INIT_PID;
    memset(p->threads->tf, 0, sizeof(*p->threads->tf));

    err = exec_kernel(p, path, argv, envp);
    if (err)
        panic("can't start %s (error %d)", path, -err);
    thread_setup_context(p->threads);
    sched_enqueue(p->threads);
}

pid_t proc_fork(void)
{
    struct process *parent = current;
    struct process *child = proc_alloc();
    struct thread *t;

    if (child == NULL)
        return -EAGAIN;
    t = child->threads;
    child->mm = mm_clone(parent->mm);
    if (child->mm == NULL) {
        proc_free(child);
        return -ENOMEM;
    }
    child->pgid = parent->pgid;
    child->sid = parent->sid;
    child->umask = parent->umask;
    child->cred = parent->cred;
    child->nodump = parent->nodump;
    vfs_proc_fork(child, parent);
    memcpy(child->sigactions, parent->sigactions, sizeof(child->sigactions));
    t->blocked = current_thread->blocked;
    t->tls_base = current_thread->tls_base;
    memcpy(child->name, parent->name, sizeof(child->name));
    if (parent->cmdline != NULL) {
        child->cmdline = kalloc(parent->cmdline_len ? parent->cmdline_len : 1);
        if (child->cmdline != NULL) {
            memcpy(child->cmdline, parent->cmdline, parent->cmdline_len);
            child->cmdline_len = parent->cmdline_len;
        }
    }
    fd_clone(child, parent);
    fpu_save(t->fpu);

    *t->tf = *current_thread->tf;
    t->tf->eax = 0;
    thread_setup_context(t);
    proc_link_child(parent, child);
    sched_enqueue(t);

    return child->pid;
}

/* ---- threads ---- */

/* The first switch to a kernel thread returns here */
static void kthread_start(void (*fn)(void *), void *arg)
{
    schedule_tail();
    irq_enable();
    fn(arg);
    panic("a kernel thread returned");
}

void kthread_create(const char *name, void (*fn)(void *), void *arg)
{
    struct process *p = kcalloc(1, sizeof(*p));
    struct thread *t = p == NULL ? NULL : thread_alloc(p, 0);
    uint32_t *sp;

    if (t == NULL)
        panic("can't start the kernel thread %s", name);
    strncpy(p->name, name, PROC_NAME_LEN - 1);
    p->next_all = kthread_list;
    kthread_list = p;
    fpu_init_state(t->fpu);
    sp = (uint32_t *) t->kstack_top;
    *--sp = (uint32_t) arg;
    *--sp = (uint32_t) fn;
    *--sp = 0;  /* return address of kthread_start */
    *--sp = (uint32_t) kthread_start;
    for (int i = 0; i < 4; i++)
        *--sp = 0;
    t->ctx_esp = (uint32_t) sp;
    sched_enqueue(t);
}

pid_t thread_create(uintptr_t entry, uintptr_t sp, uintptr_t tls, int *utid)
{
    pid_t tid = pid_alloc();
    struct thread *t = tid < 0 ? NULL : thread_alloc(current, tid);

    if (t == NULL)
        return -EAGAIN;
    if (utid != NULL)
        copy_to_user(utid, &tid, sizeof(tid));
    t->clear_tid = utid;
    t->blocked = current_thread->blocked;
    t->tls_base = tls;
    fpu_save(t->fpu);

    memset(t->tf, 0, sizeof(*t->tf));
    t->tf->cs = USER_CS;
    t->tf->ds = t->tf->es = t->tf->fs = t->tf->ss = USER_DS;
    t->tf->gs = USER_TLS;
    t->tf->eflags = EFLAGS_IF;
    t->tf->eip = entry;
    t->tf->useresp = sp;
    thread_setup_context(t);
    sched_enqueue(t);

    return tid;
}

struct thread *thread_find(pid_t tid)
{
    for (struct thread *t = current->threads; t != NULL; t = t->next)
        if (t->tid == tid)
            return t;

    return NULL;
}

void thread_set_tls(uintptr_t base)
{
    current_thread->tls_base = base;
    current_thread->tf->gs = USER_TLS;
    gdt_set_tls(base);
}

int thread_doomed(const struct thread *t)
{
    return t->proc->exiting || (t->proc->survivor != NULL && t->proc->survivor != t);
}

/* Gets the threads that must end out of their sleep. Each one ends on its way back to user mode:
   what it was doing in the kernel is over by then */
static void kick_threads(struct process *p)
{
    uint32_t flags = irq_save();

    if (p->state == PROC_STOPPED)
        p->state = PROC_ALIVE;
    for (struct thread *t = p->threads; t != NULL; t = t->next) {
        if (t->state == THREAD_STOPPED)
            sched_enqueue(t);
        else if (thread_doomed(t))
            wake_thread(t);
    }
    irq_restore(flags);
}

int proc_single_thread(void)
{
    struct process *p = current;

    if (thread_doomed(current_thread))
        return -EINTR;
    if (p->nthreads == 1)
        return 0;
    p->survivor = current_thread;
    kick_threads(p);
    while (p->nthreads > 1 && !p->exiting) {
        /* Not sleep_on: signals have to wait. Nothing here is up to interrupt handlers */
        current_thread->state = THREAD_SLEEPING;
        current_thread->sleep_wq = &p->thread_wait;
        p->thread_wait.head = current_thread;
        schedule();
    }
    p->survivor = NULL;
    if (p->exiting)
        return -EINTR;
    current_thread->tid = p->pid;

    return 0;
}

/* The last thread is ending: gives back everything but what waitpid needs */
static void proc_teardown(struct process *p)
{
    struct process *init = proc_init_process();
    struct process *parent = p->parent;
    int reaped_children = 0;

    if (p->pid == INIT_PID)
        panic("init exited (status 0x%x)", p->exit_status);

    p->exiting = 1;
    fd_close_all(p);
    vfs_proc_exit(p);
    mm_activate(NULL);
    mm_destroy(p->mm);
    p->mm = NULL;
    p->alarm_tick = 0;

    /* Orphans are adopted by init */
    while (p->children != NULL) {
        struct process *child = p->children;

        p->children = child->sibling;
        proc_link_child(init, child);
        if (child->state == PROC_ZOMBIE)
            reaped_children = 1;
    }
    if (reaped_children) {
        signal_send(init, SIGCHLD);
        wake_up(&init->child_wait);
    }

    irq_disable();
    p->threads = NULL;
    p->nthreads = 0;
    p->state = PROC_ZOMBIE;
    if (parent != NULL && (parent->sigactions[SIGCHLD].sa_handler == BUTOS_SIG_IGN)) {
        /* Nobody will wait for it */
        proc_unlink_child(p);
        p->state = PROC_DEAD;
    } else if (parent != NULL) {
        signal_child_exited(p);
        wake_up(&parent->child_wait);
    }
}

void thread_exit(void)
{
    struct thread *t = current_thread, **link;
    struct process *p = current;
    int zero = 0;

    fd_drop_held();
    if (p->nthreads == 1) {
        proc_teardown(p);
    } else {
        if (t->clear_tid != NULL && !p->exiting && copy_to_user(t->clear_tid, &zero, sizeof(zero)) == 0)
            futex_wake((uintptr_t) t->clear_tid, 1);
        irq_disable();
        for (link = &p->threads; *link != t; link = &(*link)->next)
            ;
        *link = t->next;
        p->nthreads--;
        /* A signal may have been left to it */
        signal_retarget(p);
        if (p->nthreads == 1)
            wake_up(&p->thread_wait);
    }
    irq_disable();
    t->state = THREAD_DEAD;
    schedule();
    panic("thread scheduled again after its end");
}

void proc_exit(int status)
{
    struct process *p = current;

    if (!p->exiting) {
        p->exiting = 1;
        p->exit_status = status;
        kick_threads(p);
    }
    thread_exit();
}

static int wait_match(struct process *child, pid_t pid)
{
    if (pid > 0)
        return child->pid == pid;
    if (pid == 0)
        return child->pgid == current->pgid;
    if (pid < -1)
        return child->pgid == -pid;

    return 1;
}

pid_t proc_wait(pid_t pid, int *status, int options, uint32_t *utime, uint32_t *stime)
{
    struct process *p = current;
    int interrupted = 0;

    for (;;) {
        int found = 0;

        for (struct process *c = p->children; c != NULL; c = c->sibling) {
            pid_t cpid = c->pid;

            if (!wait_match(c, pid) || c->state == PROC_DEAD)
                continue;
            found = 1;
            if (c->state == PROC_ZOMBIE) {
                *status = c->exit_status;
                *utime = c->utime + c->cutime;
                *stime = c->stime + c->cstime;
                p->cutime += *utime;
                p->cstime += *stime;
                proc_unlink_child(c);
                proc_free(c);
                return cpid;
            }
            if ((options & WUNTRACED) && c->state == PROC_STOPPED && c->stop_report) {
                *status = BUTOS_W_STOPCODE(c->stop_report);
                c->stop_report = 0;
                *utime = *stime = 0;
                return cpid;
            }
            if ((options & WCONTINUED) && c->cont_report) {
                *status = 0xFFFF;
                c->cont_report = 0;
                *utime = *stime = 0;
                return cpid;
            }
        }
        if (!found)
            return -ECHILD;
        if (options & WNOHANG)
            return 0;
        /* The signal is often the SIGCHLD of a child that can be reported now */
        if (interrupted)
            return -ERESTARTSYS;
        interrupted = sleep_on(&p->child_wait, 0) == -EINTR;
    }
}

int proc_pgrp_exists(pid_t pgid)
{
    for (struct process *p = proc_list; p != NULL; p = p->next_all)
        if (p->pgid == pgid && p->state != PROC_ZOMBIE && p->state != PROC_DEAD)
            return 1;

    return 0;
}

int proc_setpgid(pid_t pid, pid_t pgid)
{
    struct process *target = pid == 0 ? current : proc_find(pid);

    if (pgid < 0)
        return -EINVAL;
    if (target == NULL || (target != current && target->parent != current))
        return -ESRCH;
    if (pgid == 0)
        pgid = target->pid;
    if (target->pid == target->sid || target->sid != current->sid)
        return -EPERM;
    if (pgid != target->pid) {
        int ok = 0;

        for (struct process *p = proc_list; p != NULL; p = p->next_all)
            if (p->pgid == pgid && p->sid == current->sid)
                ok = 1;
        if (!ok)
            return -EPERM;
    }
    target->pgid = pgid;

    return 0;
}

pid_t proc_setsid(void)
{
    for (struct process *p = proc_list; p != NULL; p = p->next_all)
        if (p->pgid == current->pid && p->state != PROC_DEAD)
            return -EPERM;
    current->sid = current->pid;
    current->pgid = current->pid;
    current->ctty = NULL;

    return current->sid;
}
