/* Libc test cases shared by the host tests and tests/libc/pure (on butos) */
#ifndef CASES_H
#define CASES_H

extern int cases_failed, cases_checked;

void cases_fail(const char *file, int line, const char *fmt, ...);

#define CHECK(cond, ...) do { \
        cases_checked++; \
        if (!(cond)) cases_fail(__FILE__, __LINE__, __VA_ARGS__); \
    } while (0)

/* Runs every case group; tmpdir is a writable directory. Returns the failures. */
int cases_run(const char *tmpdir);

#endif
