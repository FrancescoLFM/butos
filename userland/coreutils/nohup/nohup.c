/*
 * nohup utility [argument...]: run utility immune to SIGHUP. When standard
 * output is a terminal it goes to ./nohup.out (or $HOME/nohup.out); when
 * standard error is a terminal it follows standard output. Exit status
 * 127 if utility is not found, 126 if it can't be run (or nohup fails).
 */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

int main(int argc, char *argv[])
{
    int i = 1, e;

    if (argc > 1 && strcmp(argv[1], "--") == 0)
        i++;
    if (i >= argc) {
        fprintf(stderr, "usage: nohup utility [argument...]\n");
        return 127;
    }
    if (isatty(STDOUT_FILENO)) {
        const char *name = "nohup.out";
        int fd = open(name, O_WRONLY | O_CREAT | O_APPEND, 0600);
        char *alt = NULL;
        if (fd < 0 && getenv("HOME")) {
            alt = cu_join(getenv("HOME"), "nohup.out");
            name = alt;
            fd = open(name, O_WRONLY | O_CREAT | O_APPEND, 0600);
        }
        if (fd < 0) {
            fprintf(stderr, "nohup: cannot open 'nohup.out': %s\n", strerror(errno));
            return 127;
        }
        fprintf(stderr, "nohup: ignoring input and appending output to '%s'\n", name);
        dup2(fd, STDOUT_FILENO);
        close(fd);
        free(alt);
    }
    if (isatty(STDERR_FILENO))
        dup2(STDOUT_FILENO, STDERR_FILENO);
    signal(SIGHUP, SIG_IGN);
    execvp(argv[i], argv + i);
    e = errno;
    fprintf(stderr, "nohup: %s: %s\n", argv[i], strerror(e));
    return e == ENOENT ? 127 : 126;
}
