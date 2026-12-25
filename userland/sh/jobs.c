/* Job table, job control (process groups, terminal foreground), waiting */
#include "sh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <termios.h>
#include <sys/wait.h>

int jobctl;
int ttyfd = -1;
pid_t lastbgpid;

static struct job **jobtab;
static int njobtab;
static pid_t shell_pgid;
static int seqctr;
static struct termios shell_tmodes;
static int have_tmodes;

int wait_status(int raw)
{
    if (WIFEXITED(raw))
        return WEXITSTATUS(raw);
    if (WIFSIGNALED(raw))
        return 128 + WTERMSIG(raw);
    if (WIFSTOPPED(raw))
        return 128 + WSTOPSIG(raw);
    return 0;
}

void jobs_init(void)
{
    int fd;

    if (!opt.monitor)
        return;
    fd = open("/dev/tty", O_RDWR);
    if (fd < 0) {
        fd = isatty(2) ? dup(2) : (isatty(0) ? dup(0) : -1);
        if (fd < 0) {
            opt.monitor = 0;
            return;
        }
    }
    ttyfd = fd_move_high(fd);
    fd_register(&ttyfd);
    /* Wait to be in the foreground */
    for (int tries = 0; tries < 50; tries++) {
        pid_t pg = tcgetpgrp(ttyfd);

        if (pg < 0) {
            sh_warn("can't access tty; job control turned off");
            fd_unregister(&ttyfd);
            close(ttyfd);
            ttyfd = -1;
            opt.monitor = 0;
            return;
        }
        if (pg == getpgrp())
            break;
        kill(0, SIGTTIN);
    }
    signal(SIGTSTP, SIG_IGN);
    signal(SIGTTIN, SIG_IGN);
    signal(SIGTTOU, SIG_IGN);
    shell_pgid = getpid();
    if (getpgrp() != shell_pgid)
        setpgid(0, shell_pgid);
    shell_pgid = getpgrp();
    tcsetpgrp(ttyfd, shell_pgid);
    if (tcgetattr(ttyfd, &shell_tmodes) == 0)
        have_tmodes = 1;
    jobctl = 1;
}

void jobs_forget_all(void)
{
    /* In a child: the parent's jobs are not ours (memory is just dropped) */
    jobtab = NULL;
    njobtab = 0;
}

struct job *job_new(void)
{
    struct job *j;
    int id = 1, slot = -1;

    for (;;) {
        int used = 0;

        for (int i = 0; i < njobtab; i++)
            if (jobtab[i] != NULL && jobtab[i]->id == id)
                used = 1;
        if (!used)
            break;
        id++;
    }
    for (int i = 0; i < njobtab; i++)
        if (jobtab[i] == NULL) {
            slot = i;
            break;
        }
    if (slot < 0) {
        jobtab = xrealloc(jobtab, sizeof(struct job *) * (size_t) (njobtab + 1));
        slot = njobtab++;
    }
    j = xzalloc(sizeof(*j));
    j->id = id;
    j->seq = ++seqctr;
    jobtab[slot] = j;
    return j;
}

void job_set_cmd(struct job *j, struct node *n)
{
    struct str s;

    str_init(&s);
    node_text(n, &s);
    free(j->cmd);
    j->cmd = str_release(&s);
}

void job_free(struct job *j)
{
    for (int i = 0; i < njobtab; i++)
        if (jobtab[i] == j)
            jobtab[i] = NULL;
    free(j->procs);
    free(j->cmd);
    free(j);
}

pid_t job_fork(struct job *j, int fg)
{
    pid_t pid;

    flushall();
    pid = fork();
    if (pid < 0)
        sh_error("fork: %s", strerror(errno));
    if (pid == 0) {
        if (jobctl) {
            pid_t pg = j->pgid ? j->pgid : getpid();

            setpgid(0, pg);
            if (fg)
                tcsetpgrp(ttyfd, pg);
        }
        subshell_enter(!fg);
        return 0;
    }
    if (j->pgid == 0)
        j->pgid = pid;
    if (jobctl)
        setpgid(pid, j->pgid);
    j->procs = xrealloc(j->procs, sizeof(struct proc) * (size_t) (j->nprocs + 1));
    j->procs[j->nprocs].pid = pid;
    j->procs[j->nprocs].status = 0;
    j->procs[j->nprocs].state = PS_RUNNING;
    j->nprocs++;
    j->state = PS_RUNNING;
    return pid;
}

static void job_update_state(struct job *j)
{
    int running = 0, stopped = 0;

    for (int i = 0; i < j->nprocs; i++) {
        if (j->procs[i].state == PS_RUNNING)
            running++;
        else if (j->procs[i].state == PS_STOPPED)
            stopped++;
    }
    if (running)
        j->state = PS_RUNNING;
    else if (stopped)
        j->state = PS_STOPPED;
    else
        j->state = PS_DONE;
}

struct job *job_by_pid(pid_t pid)
{
    for (int i = 0; i < njobtab; i++) {
        struct job *j = jobtab[i];

        if (j == NULL)
            continue;
        for (int k = 0; k < j->nprocs; k++)
            if (j->procs[k].pid == pid)
                return j;
    }
    return NULL;
}

/* One waitpid: >0 pid reaped/changed, 0 nothing (WNOHANG), -1 error (errno) */
static pid_t wait_one(int block)
{
    int st, options = block ? 0 : WNOHANG;
    pid_t pid;
    struct job *j;

    if (jobctl)
        options |= WUNTRACED;
    pid = waitpid(-1, &st, options);
    if (pid <= 0)
        return pid;
    j = job_by_pid(pid);
    if (j != NULL) {
        for (int k = 0; k < j->nprocs; k++) {
            if (j->procs[k].pid == pid) {
                j->procs[k].status = st;
                j->procs[k].state = WIFSTOPPED(st) ? PS_STOPPED : PS_DONE;
            }
        }
        job_update_state(j);
        j->changed = 1;
        if (j->state == PS_STOPPED)
            j->seq = ++seqctr;
    }
    return pid;
}

void jobs_reap(int block)
{
    while (wait_one(block) > 0)
        if (block)
            break;
}

int job_status(struct job *j)
{
    int st = 0;

    if (j->nprocs == 0)
        return 0;
    if (opt.pipefail) {
        for (int i = 0; i < j->nprocs; i++) {
            int s = wait_status(j->procs[i].status);

            if (s != 0)
                st = s;
        }
        return st;
    }
    return wait_status(j->procs[j->nprocs - 1].status);
}

static const char *state_text(struct job *j, char *buf, size_t size)
{
    int raw;

    if (j->state == PS_RUNNING)
        return "Running";
    if (j->state == PS_STOPPED)
        return "Stopped";
    raw = j->procs[j->nprocs - 1].status;
    if (WIFSIGNALED(raw)) {
        snprintf(buf, size, "%s", strsignal(WTERMSIG(raw)));
        return buf;
    }
    if (WEXITSTATUS(raw) != 0) {
        snprintf(buf, size, "Exit %d", WEXITSTATUS(raw));
        return buf;
    }
    return "Done";
}

static struct job *current_job(int which)
{
    struct job *best = NULL, *second = NULL;

    for (int i = 0; i < njobtab; i++) {
        struct job *j = jobtab[i];

        if (j == NULL || !j->bg)
            continue;
        if (best == NULL || j->seq > best->seq) {
            second = best;
            best = j;
        } else if (second == NULL || j->seq > second->seq) {
            second = j;
        }
    }
    return which == 0 ? best : second;
}

static void print_job(struct job *j, int mode, struct outbuf *o)
{
    char buf[64];
    char mark = j == current_job(0) ? '+' : (j == current_job(1) ? '-' : ' ');

    if (mode == 2) {
        outfmt(o, "%d\n", (int) j->pgid);
        return;
    }
    outfmt(o, "[%d]%c  ", j->id, mark);
    if (mode == 1)
        outfmt(o, "%d ", (int) j->pgid);
    outfmt(o, "%-24s%s%s\n", state_text(j, buf, sizeof(buf)), j->cmd ? j->cmd : "",
           j->state == PS_RUNNING ? " &" : "");
}

void jobs_notify(void)
{
    jobs_reap(0);
    for (int i = 0; i < njobtab; i++) {
        struct job *j = jobtab[i];

        if (j == NULL || !j->bg || !j->changed)
            continue;
        if (j->state == PS_DONE) {
            print_job(j, 0, &out2);
            job_free(j);
        } else if (j->state == PS_STOPPED) {
            print_job(j, 0, &out2);
            j->changed = 0;
        }
    }
}

int job_wait(struct job *j)
{
    int st;

    if (jobctl && j->pgid > 0)
        tcsetpgrp(ttyfd, j->pgid);
    while (j->state == PS_RUNNING) {
        pid_t r = wait_one(1);

        if (r < 0 && errno != EINTR) {
            for (int k = 0; k < j->nprocs; k++)
                j->procs[k].state = PS_DONE;
            job_update_state(j);
        }
    }
    if (jobctl) {
        tcsetpgrp(ttyfd, shell_pgid);
        if (have_tmodes)
            tcsetattr(ttyfd, TCSADRAIN, &shell_tmodes);
    }
    st = job_status(j);
    if (j->state == PS_STOPPED) {
        j->bg = 1;
        j->changed = 0;
        j->seq = ++seqctr;
        outc(&out2, '\n');
        print_job(j, 0, &out2);
        return st;
    }
    {
        int raw = j->procs[j->nprocs - 1].status;

        if (WIFSIGNALED(raw) && opt.interactive && !in_subshell) {
            int sig = WTERMSIG(raw);

            if (sig == SIGINT)
                outc(&out2, '\n');
            else if (sig != SIGPIPE)
                outfmt(&out2, "%s\n", strsignal(sig));
        }
    }
    job_free(j);
    return st;
}

struct job *job_find(const char *spec, int quiet)
{
    struct job *found = NULL;

    if (spec == NULL || strcmp(spec, "%%") == 0 || strcmp(spec, "%+") == 0 || strcmp(spec, "%") == 0) {
        found = current_job(0);
    } else if (strcmp(spec, "%-") == 0) {
        found = current_job(1);
    } else if (spec[0] == '%' && spec[1] >= '0' && spec[1] <= '9') {
        int id = atoi(spec + 1);

        for (int i = 0; i < njobtab; i++)
            if (jobtab[i] != NULL && jobtab[i]->id == id)
                found = jobtab[i];
    } else if (spec[0] == '%') {
        int contains = spec[1] == '?';
        const char *pat = spec + 1 + contains;

        for (int i = 0; i < njobtab; i++) {
            struct job *j = jobtab[i];

            if (j == NULL || j->cmd == NULL)
                continue;
            if (contains ? strstr(j->cmd, pat) != NULL : strncmp(j->cmd, pat, strlen(pat)) == 0) {
                if (found != NULL) {
                    if (!quiet)
                        sh_warn("%s: ambiguous job", spec);
                    return NULL;
                }
                found = j;
            }
        }
    } else {
        found = job_by_pid((pid_t) atoi(spec));
    }
    if (found == NULL && !quiet)
        sh_warn("%s: no such job", spec ? spec : "current");
    return found;
}

int jobs_count(void)
{
    int n = 0;

    for (int i = 0; i < njobtab; i++)
        if (jobtab[i] != NULL && jobtab[i]->bg)
            n++;
    return n;
}

int jobs_any_stopped(void)
{
    for (int i = 0; i < njobtab; i++)
        if (jobtab[i] != NULL && jobtab[i]->state == PS_STOPPED)
            return 1;
    return 0;
}

void jobs_list(int mode, int argc, char **argv)
{
    jobs_reap(0);
    if (argc > 0) {
        for (int i = 0; i < argc; i++) {
            struct job *j = job_find(argv[i], 0);

            if (j != NULL)
                print_job(j, mode, &out1);
        }
        return;
    }
    for (int i = 0; i < njobtab; i++) {
        struct job *j = jobtab[i];

        if (j == NULL || !j->bg)
            continue;
        print_job(j, mode, &out1);
        if (j->state == PS_DONE) {
            job_free(j);
        } else {
            j->changed = 0;
        }
    }
}

static void job_continue(struct job *j)
{
    for (int k = 0; k < j->nprocs; k++)
        if (j->procs[k].state == PS_STOPPED)
            j->procs[k].state = PS_RUNNING;
    job_update_state(j);
    if (jobctl)
        kill(-j->pgid, SIGCONT);
    else
        for (int k = 0; k < j->nprocs; k++)
            kill(j->procs[k].pid, SIGCONT);
}

int job_fg(struct job *j)
{
    outfmt(&out1, "%s\n", j->cmd ? j->cmd : "");
    outflush(&out1);
    j->bg = 0;
    if (jobctl)
        tcsetpgrp(ttyfd, j->pgid);
    job_continue(j);
    return job_wait(j);
}

int job_bg(struct job *j)
{
    if (j->state == PS_RUNNING)
        return 0;
    j->bg = 1;
    j->seq = ++seqctr;
    job_continue(j);
    outfmt(&out1, "[%d] %s &\n", j->id, j->cmd ? j->cmd : "");
    return 0;
}

/* `wait`: waits for j (or all background jobs when NULL); a trapped
   signal interrupts it with status 128 + signal */
static int wait_job_interruptible(struct job *j)
{
    for (;;) {
        int busy = 0;

        if (j != NULL) {
            busy = j->state == PS_RUNNING;
        } else {
            for (int i = 0; i < njobtab; i++)
                if (jobtab[i] != NULL && jobtab[i]->state == PS_RUNNING)
                    busy = 1;
        }
        if (!busy)
            break;
        if (wait_one(1) < 0) {
            if (errno == EINTR) {
                extern int last_trapped_signal;

                if (pending_signals && last_trapped_signal > 0)
                    return 128 + last_trapped_signal;
                continue;
            }
            break;
        }
    }
    return -1;
}

int wait_for_pid(pid_t pid, int interruptible)
{
    struct job *j;
    int st, r;

    (void) interruptible;
    if (pid <= 0) {
        r = wait_job_interruptible(NULL);
        if (r >= 0)
            return r;
        for (int i = 0; i < njobtab; i++)
            if (jobtab[i] != NULL && jobtab[i]->state == PS_DONE && jobtab[i]->bg)
                job_free(jobtab[i]);
        return 0;
    }
    j = job_by_pid(pid);
    if (j == NULL)
        return 127;
    r = wait_job_interruptible(j);
    if (r >= 0)
        return r;
    st = 0;
    for (int k = 0; k < j->nprocs; k++)
        if (j->procs[k].pid == pid)
            st = wait_status(j->procs[k].status);
    if (j->procs[j->nprocs - 1].pid == pid || j->state == PS_DONE) {
        if (j->state == PS_DONE)
            job_free(j);
    }
    return st;
}
