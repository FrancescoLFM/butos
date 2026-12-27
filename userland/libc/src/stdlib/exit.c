/* Process termination */

#include <stdlib.h>
#include <stdio.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>
#include "../internal/libc.h"
#include "../internal/lock.h"
#include "../internal/pthread_impl.h"

#define ATEXIT_MAX 64

static void (*handlers[ATEXIT_MAX])(void);
static int nhandlers;
static void (*quick_handlers[ATEXIT_MAX])(void);
static int nquick;
volatile int __atexit_lock;

void __libc_fini(void);

int atexit(void (*f)(void))
{
    int r = -1;

    LOCK(&__atexit_lock);
    if (nhandlers < ATEXIT_MAX) {
        handlers[nhandlers++] = f;
        r = 0;
    }
    UNLOCK(&__atexit_lock);
    return r;
}

int at_quick_exit(void (*f)(void))
{
    int r = -1;

    LOCK(&__atexit_lock);
    if (nquick < ATEXIT_MAX) {
        quick_handlers[nquick++] = f;
        r = 0;
    }
    UNLOCK(&__atexit_lock);
    return r;
}

void exit(int status)
{
    static struct __pthread *volatile first;
    struct __pthread *other = __sync_val_compare_and_swap(&first, NULL, __self());

    /* Only one thread does it: the others wait for the end. A handler may call exit again */
    while (other && other != __self())
        pause();
    while (nhandlers > 0)
        handlers[--nhandlers]();
    __libc_fini();
    __stdio_exit();
    _exit(status);
}

void _Exit(int status)
{
    _exit(status);
}

void quick_exit(int status)
{
    while (nquick > 0)
        quick_handlers[--nquick]();
    _exit(status);
}

void abort(void)
{
    struct sigaction sa;
    sigset_t set;

    raise(SIGABRT);
    /* the handler returned or the signal is ignored/blocked: force the default action */
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = SIG_DFL;
    sigaction(SIGABRT, &sa, NULL);
    sigemptyset(&set);
    sigaddset(&set, SIGABRT);
    sigprocmask(SIG_UNBLOCK, &set, NULL);
    raise(SIGABRT);
    _exit(127);
}

void __assert_fail(const char *expr, const char *file, int line, const char *func)
{
    fprintf(stderr, "%s: %s:%d: %s: Assertion `%s' failed.\n", __progname, file, line, func, expr);
    fflush(NULL);
    abort();
}
