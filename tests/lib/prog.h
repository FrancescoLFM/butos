/*
 * Helpers for testing user programs from a C test (libc based):
 * run a command with some stdin, capture stdout/stderr and the exit status,
 * compare against the expected output. Include once per test program.
 *
 *   EXPECT_OUT("hello\n", 0, NULL, "/bin/echo", "hello");
 *   EXPECT_OUT("b\na\n", 0, "a\nb\n", "/usr/bin/sort", "-r");
 *   return prog_done("echo");
 */
#ifndef TESTS_PROG_H
#define TESTS_PROG_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>

struct prog_result {
    char *out;      /* stdout, NUL terminated (malloc) */
    char *err;      /* stderr, NUL terminated (malloc) */
    int status;     /* exit code, or 128 + signal */
};

static int prog_checks, prog_failed;

static char *prog_slurp(int fd)
{
    size_t len = 0, cap = 4096;
    char *buf = malloc(cap);
    ssize_t n;

    if (buf == NULL)
        return NULL;
    while ((n = read(fd, buf + len, cap - len - 1)) > 0) {
        len += (size_t) n;
        if (cap - len < 2) {
            cap *= 2;
            buf = realloc(buf, cap);
            if (buf == NULL)
                return NULL;
        }
    }
    buf[len] = '\0';
    return buf;
}

/* Runs argv (argv[0] is the path) with input on stdin (NULL = /dev/null).
   stderr goes to a temporary file to avoid pipe deadlocks. */
static __attribute__((unused)) int prog_run(char *const argv[], const char *input, struct prog_result *res)
{
    int out[2], in[2];
    char errpath[] = "/tmp/pXXXXXX";    /* 8.3 base name for the interim FAT */
    int errfd = mkstemp(errpath);
    pid_t pid;
    int st;

    if (errfd < 0 || pipe(out) < 0 || pipe(in) < 0)
        return -1;
    pid = fork();
    if (pid < 0)
        return -1;
    if (pid == 0) {
        dup2(in[0], 0);
        dup2(out[1], 1);
        dup2(errfd, 2);
        close(in[0]); close(in[1]); close(out[0]); close(out[1]); close(errfd);
        execv(argv[0], argv);
        fprintf(stderr, "exec %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    close(in[0]);
    close(out[1]);
    if (input != NULL)
        (void) !write(in[1], input, strlen(input));
    close(in[1]);
    res->out = prog_slurp(out[0]);
    close(out[0]);
    waitpid(pid, &st, 0);
    res->status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
    lseek(errfd, 0, SEEK_SET);
    res->err = prog_slurp(errfd);
    close(errfd);
    unlink(errpath);
    return 0;
}

static __attribute__((unused)) void prog_free(struct prog_result *res)
{
    free(res->out);
    free(res->err);
}

/* Checks stdout (exact, unless expected is NULL) and the exit status */
static __attribute__((unused)) int prog_expect(int line, const char *expected, int status, const char *input,
                       char *const argv[])
{
    struct prog_result res;
    int ok;

    prog_checks++;
    if (prog_run(argv, input, &res) < 0) {
        prog_failed++;
        printf("FAIL line %d: can't run %s: %s\n", line, argv[0], strerror(errno));
        return 0;
    }
    ok = res.status == status && (expected == NULL || strcmp(res.out, expected) == 0);
    if (!ok) {
        prog_failed++;
        printf("FAIL line %d: %s", line, argv[0]);
        for (int i = 1; argv[i] != NULL; i++)
            printf(" '%s'", argv[i]);
        printf("\n  status %d (expected %d)\n  stdout: [%s]\n", res.status, status, res.out);
        if (expected != NULL)
            printf("  expected: [%s]\n", expected);
        printf("  stderr: [%s]\n", res.err);
    }
    prog_free(&res);
    return ok;
}

#define EXPECT_OUT(expected, status, input, ...) \
    prog_expect(__LINE__, expected, status, input, (char *const[]){ __VA_ARGS__, NULL })

/* Writes a whole file (for test fixtures) */
static __attribute__((unused)) int prog_write_file(const char *path, const char *data)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return -1;
    (void) !write(fd, data, strlen(data));
    return close(fd);
}

static __attribute__((unused)) int prog_done(const char *name)
{
    printf("%s: %d checks, %d failed\n", name, prog_checks, prog_failed);
    fflush(stdout);
    return prog_failed ? 1 : 0;
}

#endif
