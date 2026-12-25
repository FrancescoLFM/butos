/*
 * A subset of TinyCC's own tests/tests2 (copied to data/tests2 by the makefile,
 * with their .expect files). This source is built once per batch (t2a, t2b,
 * ...: -DBATCH=n -DNBATCH=m): batch n runs the tests whose sorted index i
 * has i % NBATCH == n, so that every test program stays well inside the
 * runner's timeout.
 *
 * Each test is run like tests2/Makefile does: "tcc -run NN_name.c [args]"
 * (or compiled to an executable for the ones listed in exe_tests), stdout
 * and stderr merged and compared with NN_name.expect like "diff -b". cwd
 * is data/tests2 (18_include includes "../tests2/18_include2.h", 40_stdio
 * writes fred.txt there).
 */
#include "tt.h"
#include <dirent.h>

#ifndef BATCH
#define BATCH 0
#endif
#ifndef NBATCH
#define NBATCH 1
#endif

#define DIR_T2 "/test/tcc/data/tests2"
#define MAX_TESTS 256

/* tests that are not meant for -run (tests2/Makefile: NORUN) */
static const char *const exe_tests[] = { "42_function_pointer", "108_constructor", NULL };

static int cmpstr(const void *a, const void *b)
{
    return strcmp(*(char *const *) a, *(char *const *) b);
}

static int in_list(const char *const *list, const char *name)
{
    for (; *list != NULL; list++)
        if (strcmp(*list, name) == 0)
            return 1;
    return 0;
}

/* Runs argv with stdout and stderr on the same pipe (like 2>&1); returns
   the output (malloc) or NULL, the exit status in *status */
static char *run_merged(char *const argv[], int *status)
{
    int fds[2], st;
    pid_t pid;
    char *out;

    if (pipe(fds) < 0)
        return NULL;
    pid = fork();
    if (pid < 0)
        return NULL;
    if (pid == 0) {
        int null = open("/dev/null", O_RDONLY);

        dup2(null, 0);
        dup2(fds[1], 1);
        dup2(fds[1], 2);
        close(fds[0]);
        close(fds[1]);
        execv(argv[0], argv);
        _exit(127);
    }
    close(fds[1]);
    out = prog_slurp(fds[0]);
    close(fds[0]);
    waitpid(pid, &st, 0);
    *status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
    return out;
}

/* Like diff -b: runs of blanks compare equal, blanks at the end of a line
   and newlines at the end of the text are ignored */
static void normalize(char *s)
{
    char *w = s;

    for (char *r = s; *r != '\0'; r++) {
        if (*r == ' ' || *r == '\t') {
            char *q = r;

            while (*q == ' ' || *q == '\t')
                q++;
            if (*q != '\n' && *q != '\0')
                *w++ = ' ';
            r = q - 1;
        } else {
            *w++ = *r;
        }
    }
    while (w > s && w[-1] == '\n')
        w--;
    *w = '\0';
}

static void run_one(const char *name)
{
    char src[128], exp[128], *expected, *out;
    char *argv[16];
    int n = 0, status, exe = in_list(exe_tests, name);

    snprintf(src, sizeof(src), "%s.c", name);
    snprintf(exp, sizeof(exp), "%s.expect", name);
    expected = read_file(exp);
    prog_checks++;
    if (expected == NULL) {
        prog_failed++;
        printf("FAIL %s: no %s\n", name, exp);
        return;
    }

    argv[n++] = TCC;
    if (strcmp(name, "76_dollars_in_identifiers") == 0)
        argv[n++] = "-fdollars-in-identifiers";
    if (exe) {
        argv[n++] = "-o";
        argv[n++] = "/tmp/t2exe";
        argv[n++] = src;
        argv[n] = NULL;
        out = run_merged(argv, &status);
        if (out == NULL || status != 0) {
            prog_failed++;
            printf("FAIL %s: compile error\n%s", name, out ? out : "");
            free(out);
            free(expected);
            return;
        }
        free(out);
        n = 0;
        argv[n++] = "/tmp/t2exe";
    } else {
        argv[n++] = "-run";
        argv[n++] = src;
    }
    if (strcmp(name, "31_args") == 0) {
        argv[n++] = "arg1"; argv[n++] = "arg2"; argv[n++] = "arg3";
        argv[n++] = "arg4"; argv[n++] = "arg5";
    } else if (strcmp(name, "46_grep") == 0) {
        argv[n++] = "[^* ]*[:a:d: ]+\\:\\*-/: $";
        argv[n++] = src;
    }
    argv[n] = NULL;

    out = run_merged(argv, &status);
    if (out == NULL) {
        prog_failed++;
        printf("FAIL %s: can't run\n", name);
    } else {
        normalize(out);
        normalize(expected);
        if (strcmp(out, expected) != 0) {
            prog_failed++;
            printf("FAIL %s (status %d)\n--- got:\n%s\n--- expected:\n%s\n---\n", name, status,
                   out, expected);
        }
    }
    free(out);
    free(expected);
    unlink("/tmp/t2exe");
}

int main(void)
{
    static char *names[MAX_TESTS];
    int count = 0;
    DIR *d = opendir(DIR_T2);
    struct dirent *e;

    if (d == NULL) {
        printf("t2: can't open %s\n", DIR_T2);
        return 1;
    }
    while ((e = readdir(d)) != NULL && count < MAX_TESTS) {
        size_t len = strlen(e->d_name);

        if (len > 2 && strcmp(e->d_name + len - 2, ".c") == 0) {
            names[count] = strdup(e->d_name);
            names[count++][len - 2] = '\0';
        }
    }
    closedir(d);
    qsort(names, count, sizeof(names[0]), cmpstr);

    if (chdir(DIR_T2) < 0)
        return 1;
    for (int i = 0; i < count; i++)
        if (i % NBATCH == BATCH)
            run_one(names[i]);
    return prog_done("t2");
}
