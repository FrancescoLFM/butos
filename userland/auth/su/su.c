/*
 * su [-|-l] [-c command] [-s shell] [user [argument...]]: become another
 * user (root by default), with the password of that user (set-user-ID root)
 *
 * -, -l        a login: new environment, home directory, login shell
 * -c command   run only this command
 * -s shell     this shell instead of the one of the user
 */

#include <err.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "auth.h"

/* Whether the shell is one of /etc/shells: others restrict the account */
static int regular_shell(const char *shell)
{
    FILE *f = fopen("/etc/shells", "re");
    char line[256];
    int found = 0;

    while (f && !found && fgets(line, sizeof line, f)) {
        line[strcspn(line, " \t\n")] = 0;
        found = *line == '/' && !strcmp(line, shell);
    }
    if (f)
        fclose(f);
    return found;
}

int main(int argc, char *argv[])
{
    static const struct option longs[] = {
        { "login", no_argument, NULL, 'l' }, { "command", required_argument, NULL, 'c' },
        { "shell", required_argument, NULL, 's' }, { NULL, 0, NULL, 0 },
    };
    const char *shell = NULL, *command = NULL, *name = "root";
    int login = 0, c, root = getuid() == 0, n = 0, i;
    struct passwd *me, *pw;
    char **args;

    /* Also after the user, as in "su - user -c command" */
    while ((c = getopt_long(argc, argv, "lc:s:", longs, NULL)) != -1) {
        switch (c) {
        case 'l': login = 1; break;
        case 'c': command = optarg; break;
        case 's': shell = optarg; break;
        default:
            fprintf(stderr, "usage: su [-|-l] [-c command] [-s shell] [user [argument...]]\n");
            return 1;
        }
    }
    if (optind < argc && !strcmp(argv[optind], "-")) {
        login = 1;
        optind++;
    }
    if (optind < argc)
        name = argv[optind++];
    if (geteuid() != 0)
        errx(1, "this program must be set-user-ID root");
    me = auth_whoami();
    pw = getpwnam(name);
    if (pw)
        pw = auth_copy_pw(pw);

    if (!root) {
        const char *p;

        /* Empty passwords are for the console: here root would be for everybody */
        if (pw && auth_state(pw) == AUTH_NONE) {
            auth_log("%s -> %s on %s: refused, no password", me->pw_name, name, auth_tty());
            errx(1, "%s has no password: set one with passwd", name);
        }
        p = auth_read_password("Password: ", 0, 0);
        if (!p || !auth_check(pw, p)) {
            auth_log("FAILED %s -> %s on %s", me->pw_name, name, auth_tty());
            sleep(2);
            errx(1, "authentication failure");
        }
    } else if (!pw)
        errx(1, "user %s does not exist", name);
    auth_log("%s -> %s on %s", me->pw_name, pw->pw_name, auth_tty());

    if (shell && !root && !regular_shell(pw->pw_shell)) {
        warnx("using the shell of %s", pw->pw_name);
        shell = NULL;
    }
    if (!shell)
        shell = pw->pw_shell;

    args = calloc((size_t) (argc - optind) + 3, sizeof *args);
    if (!args)
        err(1, NULL);
    if (command) {
        args[n++] = "-c";
        args[n++] = (char *) command;
    }
    for (i = optind; i < argc; i++)
        args[n++] = argv[i];

    if (login) {
        auth_new_env(pw);
        umask(022);
    } else {
        setenv("HOME", pw->pw_dir, 1);
        setenv("SHELL", shell, 1);
        if (pw->pw_uid != 0) {
            setenv("USER", pw->pw_name, 1);
            setenv("LOGNAME", pw->pw_name, 1);
        }
    }
    auth_become(pw);
    if (login && chdir(pw->pw_dir) < 0) {
        warn("%s", pw->pw_dir);
        if (chdir("/") < 0)
            return 1;
    }
    auth_exec_shell(shell, login, args);
}
