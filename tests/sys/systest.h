/* Helpers of the system tools tests (on top of tests/lib/prog.h) */
#ifndef SYSTEST_H
#define SYSTEST_H

#include "prog.h"

#include <stdarg.h>

/* Runs argv, returns its stdout (malloc) and stores the exit status */
#define RUN(status, ...) run_out(status, (char *const[]){ __VA_ARGS__, NULL })

static __attribute__((unused)) char *run_out(int *status, char *const argv[])
{
    struct prog_result res;

    if (prog_run(argv, NULL, &res) < 0) {
        *status = -1;
        return strdup("");
    }
    *status = res.status;
    free(res.err);
    return res.out;
}

/* A check with a printf-style failure message */
static __attribute__((unused)) int check(int ok, int line, const char *fmt, ...)
{
    va_list ap;

    prog_checks++;
    if (ok)
        return 1;
    prog_failed++;
    printf("FAIL line %d: ", line);
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
    return 0;
}

#define CHECK(cond, ...) check(!!(cond), __LINE__, __VA_ARGS__)

#endif
