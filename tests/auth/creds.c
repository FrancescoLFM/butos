/* Identity of processes: set*id, groups, signals, /proc */

#include "auth.h"

static void ids_are(uid_t r, uid_t e, uid_t s)
{
    uid_t a, b, c;

    CHECK(getresuid(&a, &b, &c) == 0);
    CHECK(a == r && b == e && c == s);
    CHECK(getuid() == r && geteuid() == e);
}

static void test_ids(void)
{
    gid_t a, b, c;

    ids_are(0, 0, 0);
    /* Down and up again through the saved id */
    CHECK(seteuid(1000) == 0);
    ids_are(0, 1000, 0);
    FAILS(setuid(1001), EPERM);
    FAILS(seteuid(1001), EPERM);
    FAILS(setgroups(0, NULL), EPERM);
    FAILS(setgid(7), EPERM);
    CHECK(seteuid(0) == 0);
    CHECK(setreuid(1000, 1001) == 0);
    ids_are(1000, 1001, 1001);
    CHECK(setreuid(1001, 1000) == 0);
    ids_are(1001, 1000, 1000);
    FAILS(seteuid(0), EPERM);
    CHECK(setuid(1001) == 0);
    ids_are(1001, 1001, 1000);
    CHECK(setresuid(1000, 1000, 1000) == 0);
    FAILS(setresuid(-1, 1001, -1), EPERM);
    FAILS(setuid(-1), EINVAL);
    FAILS(setuid(0), EPERM);
    CHECK(getresgid(&a, &b, &c) == 0 && a == 0 && b == 0 && c == 0);
}

static void test_groups(void)
{
    gid_t in[33], out[33];
    int i;

    for (i = 0; i < 33; i++)
        in[i] = (gid_t) (3000 + i);
    CHECK(setgroups(3, in) == 0);
    CHECK(getgroups(0, NULL) == 3);
    FAILS(getgroups(2, out), EINVAL);
    CHECK(getgroups(33, out) == 3 && !memcmp(in, out, 3 * sizeof(gid_t)));
    CHECK(setgroups(32, in) == 0);
    FAILS(setgroups(33, in), EINVAL);
    FAILS(setgroups(3, (gid_t *) 16), EFAULT);
    CHECK(getgroups(33, out) == 32 && out[31] == 3031);
    CHECK(initgroups("root", 0) == 0);
    CHECK(getgroups(33, out) == 2 && out[0] == 0 && out[1] == 10);
    /* All of it is inherited, also through exec */
    CHECK(setresgid(7, 8, 9) == 0);
    CHECK(setgid(8) == 0 && getgid() == 8 && getegid() == 8);
    CHECK(setgroups(1, in) == 0);
    CHECK(setuid(1234) == 0);
    CHECK(sh("test \"$(id)\" = 'uid=1234(1234) gid=8(8) groups=8(8),3000(3000)'") == 0);
}

static void idle(int sig)
{
    (void) sig;
}

static void test_signals(void)
{
    pid_t p, mine;
    int st;

    p = fork();
    if (p == 0) {
        CHECK(setuid(1000) == 0);
        for (;;)
            pause();
    }
    usleep(100000);
    AS(1001, 1001, {
        FAILS(kill(p, SIGTERM), EPERM);
        FAILS(kill(p, 0), EPERM);
        FAILS(kill(1, SIGTERM), EPERM);
        FAILS(kill(getppid(), SIGKILL), EPERM);
        /* The same session: only to go on */
        CHECK(kill(p, SIGCONT) == 0);
        /* Its own group has the test too, which isn't touched */
        signal(SIGUSR1, idle);
        CHECK(kill(0, SIGUSR1) == 0);
    });
    AS(1000, 1000, CHECK(kill(p, 0) == 0); CHECK(kill(p, SIGTERM) == 0););
    CHECK(waitpid(p, &st, 0) == p && WIFSIGNALED(st) && WTERMSIG(st) == SIGTERM);

    /* Root that borrows an identity can't be hit by its owner: the real and saved ids count */
    mine = fork();
    if (mine == 0) {
        CHECK(seteuid(1000) == 0);
        for (;;)
            pause();
    }
    usleep(100000);
    AS(1000, 1000, FAILS(kill(mine, SIGTERM), EPERM););
    CHECK(kill(mine, SIGKILL) == 0 && waitpid(mine, &st, 0) == mine);
}

static void test_proc(void)
{
    char path[64], buf[2048];
    struct stat st;
    int fd, pipefd[2];
    pid_t p, q;
    ssize_t n;

    /* p changed identity without exec: it may have root's secrets in it. q is all of 1000 */
    CHECK(pipe(pipefd) == 0);
    p = fork();
    if (p == 0) {
        CHECK(setuid(1000) == 0);
        for (;;)
            pause();
    }
    q = fork();
    if (q == 0) {
        CHECK(setgid(1000) == 0 && setuid(1000) == 0);
        execlp("sleep", "sleep", "1000", (char *) NULL);
        _exit(127);
    }
    usleep(300000);
    AS(1000, 1000, {
        snprintf(path, sizeof(path), "/proc/%d/fd", (int) p);
        FAILS(open(path, O_RDONLY), EACCES);
        snprintf(path, sizeof(path), "/proc/%d/cwd", (int) p);
        FAILS(readlink(path, buf, sizeof(buf)), EACCES);
        FAILS(chdir(path), EACCES);
        snprintf(path, sizeof(path), "/proc/%d/fd/0", (int) p);
        FAILS(open(path, O_RDONLY), EACCES);
        snprintf(path, sizeof(path), "/proc/%d/fd", (int) q);
        fd = open(path, O_RDONLY);
        CHECK(fd >= 0);
        close(fd);
        snprintf(path, sizeof(path), "/proc/%d/cwd", (int) q);
        CHECK(readlink(path, buf, sizeof(buf)) > 0);
        CHECK(stat(path, &st) == 0);
        /* Its own */
        CHECK(readlink("/proc/self/cwd", buf, sizeof(buf)) > 0);
        fd = open("/proc/self/fd", O_RDONLY);
        CHECK(fd >= 0);
    });
    AS(1001, 1001, {
        snprintf(path, sizeof(path), "/proc/%d/fd", (int) q);
        FAILS(open(path, O_RDONLY), EACCES);
        snprintf(path, sizeof(path), "/proc/%d/cwd", (int) q);
        FAILS(readlink(path, buf, sizeof(buf)), EACCES);
        /* What ps needs is for everybody */
        snprintf(path, sizeof(path), "/proc/%d/status", (int) q);
        fd = open(path, O_RDONLY);
        CHECK(fd >= 0);
        n = read(fd, buf, sizeof(buf) - 1);
        CHECK(n > 0);
        buf[n] = '\0';
        CHECK(strstr(buf, "Uid:\t1000\t1000\t1000\t1000\n") != NULL);
        FAILS(open(path, O_WRONLY), EACCES);
    });
    snprintf(path, sizeof(path), "/proc/%d/stat", (int) q);
    CHECK(stat(path, &st) == 0 && st.st_uid == 1000 && st.st_gid == 1000);
    snprintf(path, sizeof(path), "/proc/%d/stat", (int) p);
    CHECK(stat(path, &st) == 0 && st.st_uid == 0);
    snprintf(path, sizeof(path), "test $(ps -o user= -p %d) = 1000", (int) q);
    CHECK(sh(path) == 0);
    kill(p, SIGKILL);
    kill(q, SIGKILL);
    waitpid(p, NULL, 0);
    waitpid(q, NULL, 0);
}

static void isolated(void (*fn)(void))
{
    int st;
    pid_t p = fork();

    if (p == 0) {
        setpgid(0, 0);
        fn();
        _exit(0);
    }
    CHECK(waitpid(p, &st, 0) == p && st == 0);
}

int main(void)
{
    signal(SIGUSR1, SIG_IGN);
    isolated(test_ids);
    isolated(test_groups);
    isolated(test_signals);
    isolated(test_proc);
    return 0;
}
