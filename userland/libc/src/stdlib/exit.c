/* Process termination */

#include <stdlib.h>
#include <stdio.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>
#include "../internal/libc.h"

#define ATEXIT_MAX 64

static void (*handlers[ATEXIT_MAX])(void);
static int nhandlers;
static void (*quick_handlers[ATEXIT_MAX])(void);
static int nquick;

void __libc_fini(void);

int atexit(void (*f)(void))
{
    if (nhandlers == ATEXIT_MAX)
        return -1;
    handlers[nhandlers++] = f;
    return 0;
}

int at_quick_exit(void (*f)(void))
{
    if (nquick == ATEXIT_MAX)
        return -1;
    quick_handlers[nquick++] = f;
    return 0;
}

void exit(int status)
{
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
