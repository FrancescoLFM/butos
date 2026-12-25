/* setjmp/longjmp and sigsetjmp/siglongjmp out of a signal handler */

#include <setjmp.h>
#include <signal.h>
#include <string.h>
#include "t.h"

static jmp_buf jb;
static sigjmp_buf sjb;
static int calls;

static void deep(int n)
{
    volatile char pad[512];
    pad[0] = (char) n;
    if (n < 0)
        return;
    if (n == 0)
        longjmp(jb, 17);
    deep(n - 1 + 0 * pad[0]);
}

static void zero(void)
{
    longjmp(jb, 0);
}

static void on_usr1(int sig)
{
    calls++;
    siglongjmp(sjb, sig);
}

int main(void)
{
    volatile int count = 0;
    int r;
    sigset_t cur;

    r = setjmp(jb);
    if (r == 0) {
        count++;
        deep(20);
    }
    CHECK(r == 17 && count == 1, "longjmp from deep recursion r=%d count=%d", r, (int) count);

    r = setjmp(jb);
    if (r == 0)
        zero();
    CHECK(r == 1, "longjmp(0) returns 1 (%d)", r);

    signal(SIGUSR1, on_usr1);
    r = sigsetjmp(sjb, 1);
    if (r == 0)
        raise(SIGUSR1);
    sigprocmask(SIG_SETMASK, NULL, &cur);
    CHECK(r == SIGUSR1 && calls == 1, "siglongjmp out of the handler r=%d", r);
    CHECK(sigismember(&cur, SIGUSR1) == 0, "mask restored by siglongjmp");
    r = sigsetjmp(sjb, 1);
    if (r == 0)
        raise(SIGUSR1);
    CHECK(r == SIGUSR1 && calls == 2, "handler usable again");
    return t_done("setjmp");
}
