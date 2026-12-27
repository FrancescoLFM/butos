/* tee [-ai] [file...]: copy standard input to standard output and to
   each file (-a appends, -i ignores SIGINT) */

#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>
#include "cu.h"

int main(int argc, char *argv[])
{
    int c, flags = O_WRONLY | O_CREAT | O_TRUNC, status = 0, nfd;
    int *fds;
    const char **names;
    static char buf[16384];
    ssize_t n;

    while ((c = getopt(argc, argv, "ai")) != -1) {
        if (c == 'a')
            flags = O_WRONLY | O_CREAT | O_APPEND;
        else if (c == 'i')
            signal(SIGINT, SIG_IGN);
        else
            cu_usage(1, "tee [-ai] [file...]");
    }
    nfd = argc - optind + 1;
    fds = cu_xmalloc((size_t) nfd * sizeof *fds);
    names = cu_xmalloc((size_t) nfd * sizeof *names);
    fds[0] = STDOUT_FILENO;
    names[0] = "standard output";
    for (int i = 1; i < nfd; i++) {
        names[i] = argv[optind + i - 1];
        fds[i] = open(names[i], flags, 0666);
        if (fds[i] < 0) {
            warn("%s", names[i]);
            status = 1;
        }
    }
    for (;;) {
        n = read(STDIN_FILENO, buf, sizeof buf);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            warn("standard input");
            status = 1;
            break;
        }
        if (n == 0)
            break;
        for (int i = 0; i < nfd; i++) {
            if (fds[i] < 0)
                continue;
            if (cu_write_all(fds[i], buf, (size_t) n) < 0) {
                warn("%s", names[i]);
                status = 1;
                if (i > 0)
                    close(fds[i]);
                fds[i] = -1;
            }
        }
    }
    for (int i = 1; i < nfd; i++) {
        if (fds[i] >= 0 && close(fds[i]) < 0) {
            warn("%s", names[i]);
            status = 1;
        }
    }
    return status;
}
