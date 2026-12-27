/* Hardware exceptions in user mode become signals for the faulting process only */
#include "rt.h"

static volatile int zero;
/* Addresses through a volatile so the compiler can't see the bad access */
static volatile unsigned long addr_null = 0, addr_low = 4, addr_kernel = 0xC0100000;

static int null_deref(void *arg)
{
    (void) arg;
    return *(volatile int *) addr_null;
}

static int kernel_write(void *arg)
{
    (void) arg;
    *(volatile int *) addr_kernel = 1;
    return 0;
}

static int divide(void *arg)
{
    (void) arg;
    return 100 / zero;
}

static int illegal(void *arg)
{
    (void) arg;
    __asm__ __volatile__ ("ud2");
    return 0;
}

static int privileged(void *arg)
{
    (void) arg;
    __asm__ __volatile__ ("cli");
    return 0;
}

static int breakpoint(void *arg)
{
    (void) arg;
    __asm__ __volatile__ ("int3");
    return 0;
}

static void segv_exit(int sig)
{
    rt_exit(sig + 100);
}

static int handled_segv(void *arg)
{
    (void) arg;
    sig_handle(SIGSEGV, segv_exit, 0);
    return *(volatile int *) addr_low;
}

static int blocked_segv(void *arg)
{
    unsigned long set = BUTOS_SIGMASK(SIGSEGV);

    (void) arg;
    /* A synchronous fault with the signal blocked still kills */
    sc3(sigprocmask, SIG_BLOCK, &set, 0);
    return *(volatile int *) (addr_low + 4);
}

static void expect_signal(int (*fn)(void *), int sig)
{
    int status = wait_for(spawn(fn, NULL));

    if (!WIFSIGNALED(status) || WTERMSIG(status) != sig)
        fail("expected signal %d, status 0x%x", sig, status);
}

int main(int argc, char **argv, char **envp)
{
    int status;

    (void) argc;
    (void) argv;
    (void) envp;

    expect_signal(null_deref, SIGSEGV);
    expect_signal(kernel_write, SIGSEGV);
    expect_signal(divide, SIGFPE);
    expect_signal(illegal, SIGILL);
    expect_signal(privileged, SIGSEGV);
    expect_signal(breakpoint, SIGTRAP);
    expect_signal(blocked_segv, SIGSEGV);

    /* Core-dumping signals set the core flag */
    status = wait_for(spawn(null_deref, NULL));
    CHECK(WCOREDUMP(status));

    status = wait_for(spawn(handled_segv, NULL));
    CHECK(WIFEXITED(status));
    CHECK_EQ(WEXITSTATUS(status), SIGSEGV + 100);
    return 0;
}
