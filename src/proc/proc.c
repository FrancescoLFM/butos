#include <proc/proc.h>
#include <proc/sched.h>
#include <proc/signal.h>
#include <proc/exec.h>
#include <arch/cpu.h>
#include <arch/gdt.h>
#include <arch/panic.h>
#include <arch/pit.h>
#include <mm/kheap.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/wait.h>

#define PID_MAX     32768

extern void fork_trampoline(void);

struct process *current;
struct process *proc_list;

static struct process idle_process;
static uint8_t idle_fpu[FPU_STATE_SIZE] __aligned(16);
static pid_t next_pid = 1;

void proc_init(void)
{
    memset(&idle_process, 0, sizeof(idle_process));
    idle_process.state = PROC_RUNNING;
    idle_process.fpu = idle_fpu;
    fpu_init_state(idle_fpu);
    strcpy(idle_process.name, "idle");
    strcpy(idle_process.cwd, "/");
    current = &idle_process;
    proc_list = NULL;
    sched_init(&idle_process);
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

const char *proc_cwd(void)
{
    return current != NULL ? current->cwd : "/";
}

static pid_t pid_alloc(void)
{
    for (int tries = 0; tries < PID_MAX; tries++) {
        pid_t pid = next_pid++;

        if (next_pid >= PID_MAX)
            next_pid = 2;
        if (proc_find(pid) == NULL)
            return pid;
    }

    return -1;
}

static struct process *proc_alloc(void)
{
    struct process *p = kcalloc(1, sizeof(*p));
    uintptr_t stack;

    if (p == NULL)
        return NULL;
    stack = pmm_alloc_contig(KSTACK_SIZE / PAGE_SIZE);
    p->fpu = aligned_kalloc(16, FPU_STATE_SIZE);
    p->pid = pid_alloc();
    if (stack == 0 || p->fpu == NULL || p->pid < 0) {
        if (stack)
            pmm_free_contig(stack, KSTACK_SIZE / PAGE_SIZE);
        kfree(p->fpu);
        kfree(p);
        return NULL;
    }
    p->kstack = phys_to_virt(stack);
    p->kstack_top = (uint32_t) p->kstack + KSTACK_SIZE;
    p->tf = (struct trapframe *) (p->kstack_top - sizeof(struct trapframe));
    p->start_tick = ticks;
    p->umask = 022;

    p->next_all = proc_list;
    proc_list = p;

    return p;
}

/* The first switch to p returns into fork_trampoline, which irets through p->tf */
static void proc_setup_context(struct process *p)
{
    uint32_t *sp = (uint32_t *) p->tf;

    *--sp = (uint32_t) fork_trampoline;
    *--sp = 0;  /* ebp */
    *--sp = 0;  /* ebx */
    *--sp = 0;  /* esi */
    *--sp = 0;  /* edi */
    p->ctx_esp = (uint32_t) sp;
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
    pmm_free_contig(virt_to_phys(p->kstack), KSTACK_SIZE / PAGE_SIZE);
    kfree(p->fpu);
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
    strcpy(p->cwd, "/");
    memset(p->tf, 0, sizeof(*p->tf));

    err = exec_kernel(p, path, argv, envp);
    if (err)
        panic("can't start %s (error %d)", path, -err);
    proc_setup_context(p);
    sched_enqueue(p);
}

pid_t proc_fork(void)
{
    struct process *parent = current;
    struct process *child = proc_alloc();

    if (child == NULL)
        return -EAGAIN;
    child->mm = mm_clone(parent->mm);
    if (child->mm == NULL) {
        proc_free(child);
        return -ENOMEM;
    }
    child->pgid = parent->pgid;
    child->sid = parent->sid;
    child->umask = parent->umask;
    memcpy(child->cwd, parent->cwd, sizeof(child->cwd));
    memcpy(child->sigactions, parent->sigactions, sizeof(child->sigactions));
    child->blocked = parent->blocked;
    memcpy(child->name, parent->name, sizeof(child->name));
    if (parent->cmdline != NULL) {
        child->cmdline = kalloc(parent->cmdline_len ? parent->cmdline_len : 1);
        if (child->cmdline != NULL) {
            memcpy(child->cmdline, parent->cmdline, parent->cmdline_len);
            child->cmdline_len = parent->cmdline_len;
        }
    }
    fd_clone(child, parent);
    fpu_save(child->fpu);

    *child->tf = *parent->tf;
    child->tf->eax = 0;
    proc_setup_context(child);
    proc_link_child(parent, child);
    sched_enqueue(child);

    return child->pid;
}

void proc_exit(int status)
{
    struct process *p = current;
    struct process *init = proc_init_process();
    struct process *parent = p->parent;
    int reaped_children = 0;

    if (p->pid == INIT_PID)
        panic("init exited (status 0x%x)", status);

    fd_close_all(p);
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
    p->exit_status = status;
    p->state = PROC_ZOMBIE;
    if (parent != NULL && (parent->sigactions[SIGCHLD].sa_handler == BUTOS_SIG_IGN)) {
        /* Nobody will wait for it */
        proc_unlink_child(p);
        p->state = PROC_DEAD;
    } else if (parent != NULL) {
        signal_send(parent, SIGCHLD);
        wake_up(&parent->child_wait);
    }
    schedule();
    panic("exited process scheduled again");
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
        if (sleep_on(&p->child_wait, 0) == -EINTR)
            return -ERESTARTSYS;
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

    return current->sid;
}
