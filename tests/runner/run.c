/*
 * /test/run: for each suite directory /test/<suite> (sorted), runs every
 * regular file in it (sorted, subdirectories skipped) with cwd /test/<suite>,
 * one at a time, killing it after TEST_TIMEOUT seconds. Prints
 * "PASS <suite>/<name>" or "FAIL <suite>/<name> (...)", then
 * "ALL TESTS PASSED" or "TESTS FAILED" and exits QEMU through
 * reboot(BUTOS_RB_TEST_EXIT, failures).
 */

#include "rt.h"
#include <butos/ioctl.h>

#define TEST_ROOT       "/test"
#define TEST_TIMEOUT    30
#define MAX_ENTRIES     256
#define NAME_LEN        64

static char names[MAX_ENTRIES][NAME_LEN];
static volatile int timed_out;

static void on_alarm(int sig)
{
    (void) sig;
    timed_out = 1;
}

/* Lists the entries of dir of the given type (S_IFDIR or S_IFREG), sorted */
static int list(const char *dir, unsigned int type, char out[][NAME_LEN])
{
    char buf[2048], path[256];
    int n = 0;
    long fd = sc3(open, dir, O_RDONLY | O_DIRECTORY, 0), len;

    if (fd < 0)
        return 0;
    while ((len = sc3(getdents, fd, buf, sizeof(buf))) > 0) {
        for (long off = 0; off < len;) {
            struct butos_dirent *d = (struct butos_dirent *) (buf + off);
            struct stat st;

            off += d->d_reclen;
            if (d->d_name[0] == '.' || strlen(d->d_name) >= NAME_LEN || n >= MAX_ENTRIES)
                continue;
            rt_snprintf(path, sizeof(path), "%s/%s", dir, d->d_name);
            if (sc2(stat, path, &st) || (st.st_mode & S_IFMT) != type)
                continue;
            strcpy(out[n++], d->d_name);
        }
    }
    sc1(close, fd);

    for (int i = 1; i < n; i++) {
        for (int j = i; j > 0 && strcmp(out[j - 1], out[j]) > 0; j--) {
            char tmp[NAME_LEN];

            strcpy(tmp, out[j]);
            strcpy(out[j], out[j - 1]);
            strcpy(out[j - 1], tmp);
        }
    }

    return n;
}

/* Runs one test, returns 0 if it passed */
static int run_test(const char *suite, const char *dir, const char *name)
{
    char path[256];
    char *argv[] = { (char *) name, NULL };
    int status = 0;
    long pid, r;

    rt_snprintf(path, sizeof(path), "%s/%s", dir, name);
    pid = sc0(fork);
    if (pid < 0) {
        rt_printf("FAIL %s/%s (fork: %ld)\n", suite, name, pid);
        return 1;
    }
    if (pid == 0) {
        /* Own process group, so a timeout kills everything it started */
        sc2(setpgid, 0, 0);
        sig_default(SIGALRM);
        sig_default(SIGTTOU);
        sc1(chdir, dir);
        r = sc3(execve, path, argv, environ);
        rt_fprintf(2, "run: execve %s: %ld\n", path, r);
        rt_exit(127);
    }
    sc2(setpgid, pid, pid);
    /* The test owns the terminal while it runs (no SIGTTIN/SIGTTOU stops) */
    {
        long pgrp = pid;

        sc3(ioctl, 0, TIOCSPGRP, &pgrp);
    }

    timed_out = 0;
    sc1(alarm, TEST_TIMEOUT);
    for (;;) {
        r = sc3(waitpid, pid, &status, 0);
        if (r == pid)
            break;
        if (r == -EINTR && timed_out) {
            sc2(kill, -pid, SIGKILL);
            sc2(kill, pid, SIGKILL);
            continue;
        }
        if (r != -EINTR) {
            rt_printf("FAIL %s/%s (waitpid: %ld)\n", suite, name, r);
            sc1(alarm, 0);
            return 1;
        }
    }
    sc1(alarm, 0);
    {
        long self = sc0(getpid);

        sc3(ioctl, 0, TIOCSPGRP, &self);
    }
    /* Reap whatever the test left behind in its process group */
    sc2(kill, -pid, SIGKILL);
    while (sc3(waitpid, -1, &status + 0, WNOHANG) > 0)
        ;

    if (timed_out) {
        rt_printf("FAIL %s/%s (timeout)\n", suite, name);
        return 1;
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
        rt_printf("PASS %s/%s\n", suite, name);
        return 0;
    }
    if (WIFSIGNALED(status))
        rt_printf("FAIL %s/%s (signal %d)\n", suite, name, WTERMSIG(status));
    else
        rt_printf("FAIL %s/%s (status %d)\n", suite, name, WEXITSTATUS(status));
    return 1;
}

int main(int argc, char **argv, char **envp)
{
    static char suites[MAX_ENTRIES][NAME_LEN];
    int nsuites, failed = 0, total = 0;

    (void) argc;
    (void) argv;
    (void) envp;
    sig_handle(SIGALRM, on_alarm, 0);
    /* Taking the terminal back from a test's process group must not stop the runner */
    sig_handle(SIGTTOU, BUTOS_SIG_IGN, 0);

    nsuites = list(TEST_ROOT, S_IFDIR, suites);
    for (int s = 0; s < nsuites; s++) {
        char dir[128];
        int n;

        rt_snprintf(dir, sizeof(dir), "%s/%s", TEST_ROOT, suites[s]);
        n = list(dir, S_IFREG, names);
        for (int i = 0; i < n; i++) {
            failed += run_test(suites[s], dir, names[i]);
            total++;
        }
    }

    rt_printf("%d tests, %d failed\n", total, failed);
    rt_printf(failed || total == 0 ? "TESTS FAILED\n" : "ALL TESTS PASSED\n");
    sc1(sync, 0);
    sc2(reboot, BUTOS_RB_TEST_EXIT, failed ? (failed < 0x7f ? failed : 0x7f) : 0);
    return failed != 0;
}
