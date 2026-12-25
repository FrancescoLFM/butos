/*
 * Helpers of the coreutils suite, on top of tests/lib/prog.h:
 *
 *   OUT(expected, status, input, argv...)      stdout + exit status
 *   ERR(substring, status, input, argv...)     stderr contains substring
 *   CHECK(cond, fmt, ...)                      plain assertion
 *   fixture_dir("cp") -> "/tmp/cp" (emptied and created)
 *
 * File names created by the tests keep 8.3 names with base names of at
 * most 7 characters (interim FAT32 driver).
 */
#ifndef CUT_H
#define CUT_H

#include "prog.h"
#include <dirent.h>
#include <stdarg.h>
#include <sys/stat.h>

#define B(name) "/bin/" name

static void cut_fail(int line, const char *fmt, ...)
{
    va_list ap;

    prog_failed++;
    printf("FAIL line %d: ", line);
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
}

#define CHECK(cond, ...) \
    do { prog_checks++; if (!(cond)) cut_fail(__LINE__, __VA_ARGS__); } while (0)

#define OUT(expected, status, input, ...) EXPECT_OUT(expected, status, input, __VA_ARGS__)

/* stderr must contain substring (NULL: anything) and the status must match */
static __attribute__((unused)) int cut_err(int line, const char *substring, int status, const char *input,
                                           char *const argv[])
{
    struct prog_result res;
    int ok;

    prog_checks++;
    if (prog_run(argv, input, &res) < 0) {
        cut_fail(line, "can't run %s: %s", argv[0], strerror(errno));
        return 0;
    }
    ok = res.status == status && (substring == NULL || strstr(res.err, substring) != NULL);
    if (!ok) {
        cut_fail(line, "%s: status %d (expected %d)\n  stderr: [%s]\n  expected in stderr: [%s]\n  stdout: [%s]",
                 argv[0], res.status, status, res.err, substring ? substring : "", res.out);
    }
    prog_free(&res);
    return ok;
}

#define ERR(substring, status, input, ...) \
    cut_err(__LINE__, substring, status, input, (char *const[]){ __VA_ARGS__, NULL })

/* Runs a command and returns its stdout (malloc'd) and status */
static __attribute__((unused)) char *run_out(int *status, const char *input, char *const argv[])
{
    struct prog_result res;

    if (prog_run(argv, input, &res) < 0)
        return NULL;
    free(res.err);
    if (status)
        *status = res.status;
    return res.out;
}

#define RUN(status, input, ...) run_out(status, input, (char *const[]){ __VA_ARGS__, NULL })

/* Removes a tree (no dependency on the rm under test) */
static __attribute__((unused)) void remove_tree(const char *path)
{
    struct stat st;
    DIR *d;
    struct dirent *e;
    char child[512];
    char *names[256];
    int n = 0;

    if (lstat(path, &st) < 0)
        return;
    if (!S_ISDIR(st.st_mode)) {
        unlink(path);
        return;
    }
    d = opendir(path);
    if (d != NULL) {
        while ((e = readdir(d)) != NULL && n < 256)
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
                names[n++] = strdup(e->d_name);
        closedir(d);
    }
    for (int i = 0; i < n; i++) {
        snprintf(child, sizeof child, "%s/%s", path, names[i]);
        remove_tree(child);
        free(names[i]);
    }
    rmdir(path);
}

static __attribute__((unused)) const char *fixture_dir(const char *path)
{
    remove_tree(path);
    if (mkdir(path, 0755) < 0)
        printf("fixture: mkdir %s: %s\n", path, strerror(errno));
    return path;
}

static __attribute__((unused)) int exists(const char *path)
{
    struct stat st;

    return stat(path, &st) == 0;
}

static __attribute__((unused)) int is_dir(const char *path)
{
    struct stat st;

    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* Whole file in a malloc'd NUL terminated buffer (NULL if missing) */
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

static __attribute__((unused)) int file_is(const char *path, const char *content)
{
    char *s = read_file(path);
    int ok = s != NULL && strcmp(s, content) == 0;

    free(s);
    return ok;
}

#endif
