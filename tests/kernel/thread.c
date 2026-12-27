/* Threads: creation, thread local segment, futex, ends of all kinds, signals, exec and fork */
#include "rt.h"
#include <butos/thread.h>

#define STACK       (16 * 1024)
#define THREADS     8

struct thr {
    int tid;                /* the kernel clears it */
    int (*fn)(void *);
    void *arg;
    int result;
    void *self;             /* what %gs:0 must read */
};

static long futex(volatile int *addr, int op, int val, const struct timespec *deadline)
{
    return sc5(futex, addr, op, val, deadline, CLOCK_MONOTONIC);
}

static struct thr *tls(void)
{
    struct thr *t;

    __asm__ __volatile__ ("mov %%gs:0, %0" : "=r"(t));
    return t;
}

static void thread_main(void)
{
    struct thr *t = tls();

    t = (struct thr *) ((char *) t - __builtin_offsetof(struct thr, self));
    t->result = t->fn(t->arg);
    sc2(thread_exit, 0, 0);
}

static long start(struct thr *t, int (*fn)(void *), void *arg)
{
    long stack = sc6(mmap, 0, STACK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    struct butos_thread a;
    long tid;

    CHECK((unsigned long) stack < -4096UL);
    t->fn = fn;
    t->arg = arg;
    t->self = &t->self;
    a.entry = thread_main;
    a.stack = (void *) (stack + STACK - 12);
    a.tls = &t->self;
    a.tid = &t->tid;
    tid = sc1(thread_create, &a);
    if (tid <= 0)
        fail("thread_create: %ld", tid);
    return tid;
}

static int join(struct thr *t)
{
    int tid;

    while ((tid = *(volatile int *) &t->tid) != 0)
        futex(&t->tid, FUTEX_WAIT, tid, NULL);
    return t->result;
}

/* ---- counting under a lock ---- */

static volatile int lock_word, counter, stop;

static void lock(void)
{
    while (__sync_lock_test_and_set(&lock_word, 1))
        futex(&lock_word, FUTEX_WAIT, 1, NULL);
}

static void unlock(void)
{
    __sync_lock_release(&lock_word);
    futex(&lock_word, FUTEX_WAKE, 1, NULL);
}

static int count(void *arg)
{
    for (int i = 0; i < 20000; i++) {
        lock();
        counter++;
        unlock();
    }
    /* Everybody has a segment of its own, and it survives switches */
    return tls() == (void *) &((struct thr *) arg)->self && sc0(gettid) == ((struct thr *) arg)->tid ? 7 : 1;
}

static void many(void)
{
    static struct thr t[THREADS];

    for (int i = 0; i < THREADS; i++)
        CHECK(start(&t[i], count, &t[i]) != sc0(getpid));
    for (int i = 0; i < THREADS; i++)
        CHECK_EQ(join(&t[i]), 7);
    CHECK_EQ(counter, 20000 * THREADS);
}

/* ---- futex ---- */

static int wait_shared(void *arg)
{
    return futex(arg, FUTEX_WAIT, 5, NULL) == 0 ? 0 : 1;
}

static void futexes(void)
{
    volatile int word = 1, *shared;
    struct timespec ts;
    long before = now_ms(), took;
    pid_t pid;

    CHECK_EQ(futex(&word, FUTEX_WAIT, 2, NULL), -EAGAIN);
    CHECK_EQ(futex(&word, FUTEX_WAKE, 1, NULL), 0);
    CHECK_EQ(futex((int *) 16, FUTEX_WAIT, 0, NULL), -EFAULT);
    CHECK_EQ(futex((int *) ((char *) &word + 1), FUTEX_WAIT, 0, NULL), -EINVAL);
    CHECK_EQ(sc2(clock_gettime, CLOCK_MONOTONIC, &ts), 0);
    CHECK_EQ(futex(&word, FUTEX_WAIT, 1, &ts), -ETIMEDOUT);
    ts.tv_nsec += 100000000;
    if (ts.tv_nsec >= 1000000000) {
        ts.tv_nsec -= 1000000000;
        ts.tv_sec++;
    }
    CHECK_EQ(futex(&word, FUTEX_WAIT, 1, &ts), -ETIMEDOUT);
    took = now_ms() - before;
    if (took < 90 || took > 1000)
        fail("a wait of 100 ms took %ld", took);

    /* Between processes, through shared memory */
    shared = (int *) sc6(mmap, 0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    shared[3] = 5;
    pid = spawn(wait_shared, (void *) &shared[3]);
    for (int i = 0; i < 100 && futex(&shared[3], FUTEX_WAKE, 1, NULL) == 0; i++)
        sleep_ms(10);
    CHECK_EQ(wait_for(pid), 0);
    /* but not through private memory */
    word = 5;
    pid = spawn(wait_shared, (void *) &word);
    sleep_ms(50);
    CHECK_EQ(futex(&word, FUTEX_WAKE, 1, NULL), 0);
    sc2(kill, pid, SIGKILL);
    CHECK_EQ(WTERMSIG(wait_for(pid)), SIGKILL);
}

/* ---- ends ---- */

static int fds[2];

static int sleeper(void *arg)
{
    char c;

    (void) arg;
    return (int) sc3(read, fds[0], &c, 1);
}

static int spinner(void *arg)
{
    (void) arg;
    while (!stop)
        ;
    return 0;
}

static int late_exit(void *arg)
{
    (void) arg;
    sleep_ms(50);
    sc1(exit, 9);
    return 0;
}

static int do_fault(void *arg)
{
    volatile int *bad = arg;

    *bad = 1;
    return 0;
}

static int do_exec(void *arg)
{
    char *argv[] = { "sh", "-c", "exit $((6 * 7))", NULL };

    (void) arg;
    return (int) sc3(execve, "/bin/sh", argv, environ);
}

static int bad_exec(void *arg)
{
    char *argv[] = { "nothing", NULL };

    (void) arg;
    return (int) sc3(execve, "/nothing", argv, environ);
}

static struct thr a, b, c;

/* Each runs in a process of its own */
static int exit_kills_threads(void *arg)
{
    start(&a, sleeper, NULL);
    start(&b, spinner, NULL);
    sleep_ms(20);
    if (arg != NULL)
        start(&c, arg, (void *) 16);
    else
        return 3;
    for (;;)
        sc0(pause);
}

static int main_leaves(void *arg)
{
    (void) arg;
    start(&a, late_exit, NULL);
    sc2(thread_exit, 0, 0);
    return 1;
}

static int all_leave(void *arg)
{
    (void) arg;
    stop = 1;
    start(&a, spinner, NULL);
    sc2(thread_exit, 0, 0);
    return 1;
}

static int forker(void *arg)
{
    pid_t pid = (pid_t) sc0(fork);

    (void) arg;
    if (pid == 0) {
        /* Only this thread is there, with the segment it had, and is the main one now */
        if (sc0(gettid) != sc0(getpid) || tls() != (void *) &a.self || b.tid == 0)
            rt_exit(1);
        rt_exit(5);
    }
    return WEXITSTATUS(wait_for(pid));
}

static void ends(void)
{
    long mem;
    char *p;

    CHECK_EQ(sc1(pipe, fds), 0);
    CHECK_EQ(wait_for(spawn(exit_kills_threads, NULL)), 3 << 8);
    CHECK_EQ(wait_for(spawn(exit_kills_threads, late_exit)), 9 << 8);
    CHECK_EQ(WTERMSIG(wait_for(spawn(exit_kills_threads, do_fault))), SIGSEGV);
    CHECK_EQ(wait_for(spawn(exit_kills_threads, do_exec)), 42 << 8);
    CHECK_EQ(wait_for(spawn(main_leaves, NULL)), 9 << 8);
    CHECK_EQ(wait_for(spawn(all_leave, NULL)), 0);

    /* A failed exec costs nothing */
    start(&b, spinner, NULL);
    start(&a, bad_exec, NULL);
    CHECK_EQ(join(&a), -ENOENT);
    CHECK(b.tid != 0);
    start(&a, forker, NULL);
    CHECK_EQ(join(&a), 5);
    stop = 1;
    CHECK_EQ(join(&b), 0);
    stop = 0;

    /* A descriptor closed under the feet of who is reading from it, then closed on both sides */
    start(&a, sleeper, NULL);
    sleep_ms(20);
    CHECK_EQ(sc1(close, fds[0]), 0);
    CHECK_EQ(sc3(write, fds[1], "x", 1), 1);
    CHECK_EQ(join(&a), 1);
    sig_handle(SIGPIPE, BUTOS_SIG_IGN, 0);
    CHECK_EQ(sc3(write, fds[1], "x", 1), -EPIPE);
    CHECK_EQ(sc1(close, fds[1]), 0);

    /* thread_exit unmaps the stack */
    mem = sc6(mmap, 0, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    p = (char *) mem;
    p[0] = 1;
    {
        struct butos_thread t = { thread_main, NULL, &b.self, &b.tid };
        extern void exit_unmap(void);

        *(long *) (mem + 8000) = mem;
        t.stack = (void *) (mem + 8000);
        t.entry = exit_unmap;
        t.tid = NULL;
        CHECK(sc1(thread_create, &t) > 0);
        for (int i = 0; i < 100 && sc3(mprotect, mem, 8192, PROT_READ) == 0; i++)
            sleep_ms(10);
        CHECK_EQ(sc3(mprotect, mem, 8192, PROT_READ), -ENOMEM);
    }
}

__asm__ (".globl exit_unmap\n"
         "exit_unmap: pop %ebx\n mov $8192, %ecx\n mov $112, %eax\n int $0x80\n");

/* ---- signals ---- */

static volatile int got_tid, got_sig;

static void on_signal(int sig)
{
    got_sig = sig;
    got_tid = (int) sc0(gettid);
}

static int napper(void *arg)
{
    unsigned long none = 0;

    (void) arg;
    sc3(sigprocmask, SIG_SETMASK, &none, NULL);
    return (int) sc0(pause);
}

static int stopper(void *arg)
{
    (void) arg;
    start(&a, spinner, NULL);
    while (!stop)
        counter++;
    return 0;
}

static int waiter(void *arg)
{
    unsigned long set = BUTOS_SIGMASK(SIGCHLD) | BUTOS_SIGMASK(SIGUSR2);
    siginfo_t info;

    (void) arg;
    if (sc3(sigtimedwait, &set, &info, NULL) != SIGUSR2 || info.si_signo != SIGUSR2)
        return 1;
    return sc3(sigtimedwait, &set, &info, NULL) == SIGCHLD ? 0 : 2;
}

static void signals(void)
{
    unsigned long all = ~0UL, none = 0, set = BUTOS_SIGMASK(SIGUSR2);
    struct timespec tenth = { 0, 100000000 };
    siginfo_t info;
    long tid;
    int status;
    pid_t pid;

    sig_handle(SIGUSR1, on_signal, 0);
    CHECK_EQ(sc3(sigprocmask, SIG_SETMASK, &all, NULL), 0);

    /* To the process: the thread that doesn't block it wakes up for it */
    tid = start(&a, napper, NULL);
    sleep_ms(20);
    CHECK_EQ(sc2(kill, sc0(getpid), SIGUSR1), 0);
    CHECK_EQ(join(&a), -EINTR);
    CHECK_EQ(got_tid, tid);
    CHECK_EQ(got_sig, SIGUSR1);

    /* To a thread: nobody else gets it */
    got_sig = 0;
    CHECK_EQ(sc2(tkill, sc0(gettid), SIGUSR1), 0);
    start(&a, napper, NULL);
    sleep_ms(30);
    CHECK_EQ(got_sig, 0);
    CHECK_EQ(sc3(sigprocmask, SIG_SETMASK, &none, NULL), 0);
    CHECK_EQ(got_tid, sc0(gettid));
    CHECK(a.tid != 0);
    CHECK_EQ(sc2(tkill, a.tid, SIGUSR1), 0);
    CHECK_EQ(join(&a), -EINTR);
    CHECK_EQ(sc2(tkill, 1, SIGUSR1), -ESRCH);

    /* sigtimedwait takes blocked signals, even those ignored by default */
    CHECK_EQ(sc3(sigprocmask, SIG_SETMASK, &all, NULL), 0);
    CHECK_EQ(sc3(sigtimedwait, &set, &info, &tenth), -EAGAIN);
    CHECK_EQ(sc2(kill, sc0(getpid), SIGUSR2), 0);
    CHECK_EQ(sc3(sigtimedwait, &set, &info, &tenth), SIGUSR2);
    CHECK_EQ(info.si_pid, sc0(getpid));
    start(&a, waiter, NULL);
    sleep_ms(20);
    CHECK_EQ(sc2(kill, sc0(getpid), SIGUSR2), 0);
    sleep_ms(20);
    CHECK_EQ(wait_for(spawn(late_exit, NULL)), 9 << 8);
    CHECK_EQ(join(&a), 0);
    CHECK_EQ(sc3(sigprocmask, SIG_SETMASK, &none, NULL), 0);

    /* SIGSTOP stops every thread, SIGCONT and SIGKILL wake them up */
    pid = spawn(stopper, NULL);
    sleep_ms(50);
    CHECK_EQ(sc2(kill, pid, SIGSTOP), 0);
    CHECK_EQ(sc3(waitpid, pid, &status, WUNTRACED), pid);
    CHECK(WIFSTOPPED(status));
    {
        char buf[600], path[32];

        rt_snprintf(path, sizeof(path), "/proc/%d/status", pid);
        CHECK(read_file(path, buf, sizeof(buf)) > 0);
        CHECK(strstr(buf, "T (stopped)") && strstr(buf, "Threads:\t2"));
        CHECK_EQ(sc2(kill, pid, SIGCONT), 0);
        sleep_ms(30);
        CHECK(read_file(path, buf, sizeof(buf)) > 0);
        CHECK(strstr(buf, "R (running)"));
    }
    CHECK_EQ(sc2(kill, pid, SIGSTOP), 0);
    sleep_ms(30);
    CHECK_EQ(sc2(kill, pid, SIGKILL), 0);
    CHECK_EQ(WTERMSIG(wait_for(pid)), SIGKILL);
}

static int churn(void *arg)
{
    (void) arg;
    return 0;
}

int main(int argc, char **argv, char **envp)
{
    struct butos_meminfo before, after;

    (void) argc;
    (void) argv;
    (void) envp;
    many();
    futexes();
    ends();
    signals();

    CHECK_EQ(sc1(meminfo, &before), 0);
    for (int i = 0; i < 500; i++) {
        start(&a, churn, NULL);
        join(&a);
    }
    CHECK_EQ(sc1(meminfo, &after), 0);
    /* Its stack is left there (the test never unmaps it): one page touched and its table */
    if (after.free_kb + 500 * 4 + 512 < before.free_kb || after.kheap_kb > before.kheap_kb + 64)
        fail("500 threads lost %ld kB, heap %ld kB", before.free_kb - after.free_kb, after.kheap_kb - before.kheap_kb);
    return 0;
}
