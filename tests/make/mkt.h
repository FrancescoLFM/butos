/* Helpers of the make tests: a scratch directory per test, make runs in it */
#ifndef MKT_H
#define MKT_H

#include "prog.h"

#include <stdarg.h>
#include <sys/stat.h>
#include <time.h>
#include <utime.h>

static char mk_dir[64];

/* Creates /tmp/<name> (idempotent: files are rewritten by each run) */
static __attribute__((unused)) void mk_setup(const char *name)
{
    snprintf(mk_dir, sizeof(mk_dir), "/tmp/%s", name);
    mkdir(mk_dir, 0755);
}

static __attribute__((unused)) const char *mk_path(const char *file)
{
    static char buf[4][128];
    static int k;

    k = (k + 1) % 4;
    snprintf(buf[k], sizeof(buf[k]), "%s/%s", mk_dir, file);
    return buf[k];
}

static __attribute__((unused)) void mk_file(const char *file, const char *text)
{
    prog_write_file(mk_path(file), text);
}

static __attribute__((unused)) void mk_rm(const char *file)
{
    unlink(mk_path(file));
}

/* Sets a file's modification time to now + delta seconds; 0 if it worked */
static __attribute__((unused)) int mk_age(const char *file, long delta)
{
    struct utimbuf ub;
    struct stat st;

    ub.actime = ub.modtime = time(NULL) + delta;
    if (utime(mk_path(file), &ub) < 0 || stat(mk_path(file), &st) < 0)
        return -1;
    /* FAT keeps 2 second resolution */
    return st.st_mtime >= ub.modtime - 2 && st.st_mtime <= ub.modtime + 2 ? 0 : -1;
}

static __attribute__((unused)) int mk_exists(const char *file)
{
    struct stat st;

    return stat(mk_path(file), &st) == 0;
}

/* make -C <dir> --no-print-directory args... */
#define MAKE(expected, status, ...) \
    prog_expect(__LINE__, expected, status, NULL, \
                (char *const[]){ "/usr/bin/make", "-C", mk_dir, "--no-print-directory", __VA_ARGS__, NULL })

/* Like MAKE, but checks that stderr contains msg */
#define MAKE_ERR(msg, status, ...) \
    mk_expect_err(__LINE__, msg, status, \
                  (char *const[]){ "/usr/bin/make", "-C", mk_dir, "--no-print-directory", __VA_ARGS__, NULL })

static __attribute__((unused)) int mk_expect_err(int line, const char *msg, int status, char *const argv[])
{
    struct prog_result r;
    int ok;

    prog_checks++;
    if (prog_run(argv, NULL, &r) < 0) {
        prog_failed++;
        printf("FAIL line %d: can't run make\n", line);
        return 0;
    }
    ok = r.status == status && strstr(r.err, msg) != NULL;
    if (!ok) {
        prog_failed++;
        printf("FAIL line %d: status %d (expected %d)\n  stdout: [%s]\n  stderr: [%s]\n  expected in stderr: [%s]\n",
               line, r.status, status, r.out, r.err, msg);
    }
    prog_free(&r);
    return ok;
}

static __attribute__((unused)) int have_sh(void)
{
    return access("/bin/sh", X_OK) == 0;
}

#endif
