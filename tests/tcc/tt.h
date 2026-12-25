/*
 * Shared helpers of the tcc suite: run the compiler and the programs it
 * builds through tests/lib/prog.h. Sources are in data/ (cwd = /test/tcc),
 * outputs go to /tmp with short names (FAT 8.3).
 */
#ifndef TESTS_TCC_TT_H
#define TESTS_TCC_TT_H

#include "prog.h"

#define TCC "/usr/bin/tcc"

/* Runs a command without input, expects its stdout and exit status */
#define RUN(expected, status, ...) EXPECT_OUT(expected, status, NULL, __VA_ARGS__)

/* Compiling must succeed silently */
#define BUILD(...) EXPECT_OUT("", 0, NULL, TCC, __VA_ARGS__)

/* Runs argv and checks that stderr contains needle (NULL: anything) and the
   status is nonzero (want_fail) or zero */
static __attribute__((unused)) int expect_err(int line, const char *needle, int want_fail,
                                              char *const argv[])
{
    struct prog_result res;
    int ok;

    prog_checks++;
    if (prog_run(argv, NULL, &res) < 0) {
        prog_failed++;
        printf("FAIL line %d: can't run %s\n", line, argv[0]);
        return 0;
    }
    ok = (want_fail ? res.status != 0 : res.status == 0)
        && (needle == NULL ? res.err[0] != '\0' : strstr(res.err, needle) != NULL);
    if (!ok) {
        prog_failed++;
        printf("FAIL line %d: %s: status %d, stderr [%s], wanted '%s'\n", line, argv[0],
               res.status, res.err, needle ? needle : "(any)");
    }
    prog_free(&res);
    return ok;
}

#define EXPECT_ERR(needle, want_fail, ...) \
    expect_err(__LINE__, needle, want_fail, (char *const[]){ __VA_ARGS__, NULL })

/* Reads a whole file (malloc), NULL on error */
static __attribute__((unused)) char *read_file(const char *path)
{
    int fd = open(path, O_RDONLY);
    char *s;

    if (fd < 0)
        return NULL;
    s = prog_slurp(fd);
    close(fd);
    return s;
}

#endif
