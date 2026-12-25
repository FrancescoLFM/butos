/*
 * env [-i] [-u name]... [name=value]... [utility [argument...]]
 * Runs utility with a modified environment, or prints the environment.
 * -i (or a lone "-") starts from an empty environment, -u removes a
 * variable. Exit status 127 when utility is not found, 126 when it can't
 * be run.
 */

#include <err.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

extern char **environ;

int main(int argc, char *argv[])
{
    int c, i;

    while ((c = getopt(argc, argv, "+iu:")) != -1) {
        switch (c) {
        case 'i':
            clearenv();
            break;
        case 'u':
            if (unsetenv(optarg) < 0)
                err(125, "cannot unset '%s'", optarg);
            break;
        default:
            fprintf(stderr, "usage: env [-i] [-u name]... [name=value]... [utility [argument...]]\n");
            return 125;
        }
    }
    i = optind;
    if (i < argc && strcmp(argv[i], "-") == 0) {
        clearenv();
        i++;
    }
    for (; i < argc && strchr(argv[i], '=') != NULL; i++) {
        char *eq = strchr(argv[i], '=');
        *eq = '\0';
        if (argv[i][0] == '\0' || setenv(argv[i], eq + 1, 1) < 0) {
            *eq = '=';
            errx(125, "cannot set '%s'", argv[i]);
        }
    }
    if (i >= argc) {
        for (char **e = environ; *e; e++)
            puts(*e);
        return cu_finish(0);
    }
    execvp(argv[i], argv + i);
    c = errno;
    warn("%s", argv[i]);
    return c == ENOENT ? 127 : 126;
}
