/* execve helper: checks the argv/envp the "exec" test passes (mode in argv[1]) */
#include "rt.h"

static const char *getenv_(const char *name)
{
    size_t len = strlen(name);

    for (char **e = environ; *e; e++)
        if (!strncmp(*e, name, len) && (*e)[len] == '=')
            return *e + len + 1;
    return NULL;
}

int main(int argc, char **argv, char **envp)
{
    (void) envp;
    if (argc < 2)
        return 10;
    if (!strcmp(argv[1], "args")) {
        /* argchk args one "two words" '' -> argc 5 */
        if (argc != 5 || strcmp(argv[2], "one") || strcmp(argv[3], "two words") || argv[4][0] != '\0')
            return 11;
        if (argv[5] != NULL)
            return 12;
        if (getenv_("FOO") == NULL || strcmp(getenv_("FOO"), "bar") || getenv_("EMPTY") == NULL)
            return 13;
        if (getenv_("PATH") != NULL)
            return 14;
        return 42;
    }
    if (!strcmp(argv[1], "stdout")) {
        /* fd 1 is the pipe set up with dup2 before execve */
        write_full(1, "hello through exec\n", 19);
        /* fd 5 was O_CLOEXEC, fd 6 not */
        if (sc3(fcntl, 5, F_GETFD, 0) != -EBADF)
            return 20;
        if (sc3(fcntl, 6, F_GETFD, 0) != 0)
            return 21;
        return 0;
    }
    if (!strcmp(argv[1], "shebang")) {
        /* #!/test/kernel/bin/argchk shebang -> argv: interp, "shebang", script, "x" */
        if (argc != 4 || strcmp(argv[2], "/tmp/script.sh") || strcmp(argv[3], "x"))
            return 30;
        return 43;
    }
    if (!strcmp(argv[1], "sigmask")) {
        /* The signal mask and ignored signals survive execve, handlers don't */
        unsigned long mask = 0;
        struct butos_sigaction sa;

        sc3(sigprocmask, SIG_BLOCK, NULL, &mask);
        if (!(mask & BUTOS_SIGMASK(SIGUSR1)))
            return 40;
        sc3(sigaction, SIGUSR2, NULL, &sa);
        if (sa.sa_handler != BUTOS_SIG_IGN)
            return 41;
        sc3(sigaction, SIGTERM, NULL, &sa);
        if (sa.sa_handler != BUTOS_SIG_DFL)
            return 42;
        return 44;
    }
    return 99;
}
