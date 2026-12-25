/*
 * watch - run a command periodically, showing its output full screen
 *
 *   watch [-n seconds] [-t] [-e] command [argument...]
 *
 * A single argument runs through /bin/sh -c; more arguments are executed
 * directly. Stop with Ctrl+C.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>

int main(int argc, char **argv)
{
    double interval = 2;
    int title = 1, errexit = 0, i;

    for (i = 1; i < argc && argv[i][0] == '-'; i++) {
        if (strcmp(argv[i], "-n") == 0 && i + 1 < argc)
            interval = strtod(argv[++i], NULL);
        else if (strncmp(argv[i], "-n", 2) == 0 && argv[i][2])
            interval = strtod(argv[i] + 2, NULL);
        else if (strcmp(argv[i], "-t") == 0)
            title = 0;
        else if (strcmp(argv[i], "-e") == 0)
            errexit = 1;
        else if (strcmp(argv[i], "--") == 0) {
            i++;
            break;
        } else {
            fprintf(stderr, "Usage: watch [-n seconds] [-t] [-e] command [argument...]\n");
            return 2;
        }
    }
    if (i >= argc) {
        fprintf(stderr, "Usage: watch [-n seconds] [-t] [-e] command [argument...]\n");
        return 2;
    }
    if (interval < 0.1)
        interval = 0.1;
    for (;;) {
        pid_t pid;
        int st;
        struct timespec ts;

        printf("\033[H\033[2J");
        if (title) {
            time_t now = time(NULL);
            struct tm tm;

            gmtime_r(&now, &tm);
            printf("Every %.1fs: ", interval);
            for (int k = i; k < argc; k++)
                printf("%s%s", argv[k], k + 1 < argc ? " " : "");
            printf("    %02d:%02d:%02d\n\n", tm.tm_hour, tm.tm_min, tm.tm_sec);
        }
        fflush(stdout);
        pid = fork();
        if (pid < 0) {
            perror("watch: fork");
            return 1;
        }
        if (pid == 0) {
            if (argc - i == 1)
                execl("/bin/sh", "sh", "-c", argv[i], (char *) NULL);
            else
                execvp(argv[i], argv + i);
            fprintf(stderr, "watch: %s: %s\n", argv[i], strerror(errno));
            _exit(127);
        }
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
            ;
        if (errexit && !(WIFEXITED(st) && WEXITSTATUS(st) == 0)) {
            fprintf(stderr, "watch: command exit with a non-zero status\n");
            return 1;
        }
        ts.tv_sec = (time_t) interval;
        ts.tv_nsec = (long) ((interval - (double) ts.tv_sec) * 1e9);
        nanosleep(&ts, NULL);
    }
}
