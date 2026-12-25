/* Tiny check helpers shared by the libc tests */
#ifndef T_H
#define T_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static int t_failed, t_checked;

#define CHECK(cond, ...) do { \
        t_checked++; \
        if (!(cond)) { \
            t_failed++; \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__); \
            fprintf(stderr, " (errno %d: %s)\n", errno, strerror(errno)); \
        } \
    } while (0)

/* Prints the summary and returns the exit status */
static inline int t_done(const char *name)
{
    printf("%s: %d checks, %d failed\n", name, t_checked, t_failed);
    fflush(stdout);
    return t_failed ? 1 : 0;
}

#endif
