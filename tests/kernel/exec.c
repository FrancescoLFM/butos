/* execve: argv/envp layout, auxv-independent checks, dup2 and O_CLOEXEC across exec, #! scripts, errors */
#include "rt.h"

#define ARGCHK "/test/kernel/bin/argchk"

static void dummy(int sig)
{
    (void) sig;
}

static int exec_args(void *arg)
{
    char *argv[] = { "argchk", "args", "one", "two words", "", NULL };
    char *envp[] = { "FOO=bar", "EMPTY=", NULL };

    (void) arg;
    sc3(execve, ARGCHK, argv, envp);
    return 100;
}

static int pipefd[2];

static int exec_stdout(void *arg)
{
    char *argv[] = { "argchk", "stdout", NULL };
    long fd;

    (void) arg;
    sc2(dup2, pipefd[1], 1);
    sc1(close, pipefd[0]);
    sc1(close, pipefd[1]);
    fd = sc3(open, "/dev/null", O_RDONLY | O_CLOEXEC, 0);
    if (sc2(dup2, fd, 6) != 6 || sc3(fcntl, fd, F_DUPFD_CLOEXEC, 5) != 5)
        return 101;
    sc1(close, fd);
    sc3(execve, ARGCHK, argv, environ);
    return 102;
}

static int exec_script(void *arg)
{
    char *argv[] = { "script", "x", NULL };

    (void) arg;
    sc3(execve, "/tmp/script.sh", argv, environ);
    return 103;
}

static int exec_sigmask(void *arg)
{
    char *argv[] = { "argchk", "sigmask", NULL };
    unsigned long set = BUTOS_SIGMASK(SIGUSR1);
    struct butos_sigaction sa;

    (void) arg;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = BUTOS_SIG_IGN;
    sc3(sigaction, SIGUSR2, &sa, 0);
    sig_handle(SIGTERM, dummy, 0);
    sc3(sigprocmask, SIG_BLOCK, &set, 0);
    sc3(execve, ARGCHK, argv, environ);
    return 104;
}

int main(int argc, char **argv, char **envp)
{
    char buf[64];
    int status;
    pid_t pid;

    (void) argc;
    (void) argv;
    (void) envp;

    status = wait_for(spawn(exec_args, NULL));
    CHECK(WIFEXITED(status));
    CHECK_EQ(WEXITSTATUS(status), 42);

    CHECK_EQ(sc1(pipe, pipefd), 0);
    pid = spawn(exec_stdout, NULL);
    sc1(close, pipefd[1]);
    CHECK_EQ(read_full(pipefd[0], buf, sizeof(buf)), 19);
    CHECK(!memcmp(buf, "hello through exec\n", 19));
    sc1(close, pipefd[0]);
    status = wait_for(pid);
    CHECK_EQ(status, 0);

    CHECK(write_file("/tmp/script.sh", "#!" ARGCHK " shebang\n", strlen("#!" ARGCHK " shebang\n")) > 0);
    /* Scripts need the execute permission (tmpfs keeps the mode of the creation) */
    CHECK_EQ(sc2(chmod, "/tmp/script.sh", 0755), 0);
    status = wait_for(spawn(exec_script, NULL));
    CHECK(WIFEXITED(status));
    CHECK_EQ(WEXITSTATUS(status), 43);
    CHECK_EQ(sc1(unlink, "/tmp/script.sh"), 0);

    status = wait_for(spawn(exec_sigmask, NULL));
    CHECK(WIFEXITED(status));
    CHECK_EQ(WEXITSTATUS(status), 44);

    /* Errors leave the caller untouched */
    {
        char *av[] = { "x", NULL };
        CHECK_EQ(sc3(execve, "/nonexist", av, environ), -ENOENT);
        CHECK_EQ(sc3(execve, "/test", av, environ), -EACCES);
        CHECK(write_file("/tmp/notelf", "hello world, not an ELF\n", 24) == 24);
        /* Without execute permission it's EACCES, with it the format is wrong */
        CHECK_EQ(sc3(execve, "/tmp/notelf", av, environ), -EACCES);
        CHECK_EQ(sc2(chmod, "/tmp/notelf", 0755), 0);
        CHECK_EQ(sc3(execve, "/tmp/notelf", av, environ), -ENOEXEC);
        CHECK_EQ(sc1(unlink, "/tmp/notelf"), 0);
        CHECK_EQ(sc3(execve, (char *) 16, av, environ), -EFAULT);
        CHECK_EQ(sc3(execve, ARGCHK, (char **) 16, environ), -EFAULT);
    }
    return 0;
}
