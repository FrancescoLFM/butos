/*
 * kill - send a signal to processes
 *
 *   kill [-s signal | -signal | -n number] pid|-pgid...
 *   kill -l [exit_status|signal...]
 *   kill -L
 */
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>

static const char *const names[] = {
    "0", "HUP", "INT", "QUIT", "ILL", "TRAP", "ABRT", "BUS", "FPE", "KILL", "USR1", "SEGV",
    "USR2", "PIPE", "ALRM", "TERM", "STKFLT", "CHLD", "CONT", "STOP", "TSTP", "TTIN", "TTOU",
    "URG", "XCPU", "XFSZ", "VTALRM", "PROF", "WINCH", "IO", "PWR", "SYS",
};
#define NSIGNALS ((int) (sizeof(names) / sizeof(names[0])))

static int sig_number(const char *s)
{
    char *end;
    long n;

    if (isdigit((unsigned char) *s)) {
        n = strtol(s, &end, 10);
        return *end == '\0' && n >= 0 && n < NSIGNALS ? (int) n : -1;
    }
    if (strncasecmp(s, "SIG", 3) == 0)
        s += 3;
    for (int i = 1; i < NSIGNALS; i++)
        if (strcasecmp(s, names[i]) == 0)
            return i;
    if (strcasecmp(s, "IOT") == 0)
        return SIGABRT;
    if (strcasecmp(s, "CLD") == 0)
        return SIGCHLD;
    if (strcasecmp(s, "POLL") == 0)
        return SIGIO;
    return -1;
}

static void usage(void)
{
    fprintf(stderr, "Usage: kill [-s signal | -signal] pid...\n"
                    "       kill -l [exit_status]\n");
    exit(2);
}

static int list(int argc, char **argv, int table)
{
    int ret = 0;

    if (argc == 0) {
        for (int i = 1; i < NSIGNALS; i++) {
            if (table)
                printf("%2d) SIG%-8s%s", i, names[i], i % 5 == 0 ? "\n" : " ");
            else
                printf("%s%s", names[i], i == NSIGNALS - 1 ? "\n" : " ");
        }
        if (table && (NSIGNALS - 1) % 5 != 0)
            putchar('\n');
        return 0;
    }
    for (int i = 0; i < argc; i++) {
        if (isdigit((unsigned char) argv[i][0])) {
            long n = strtol(argv[i], NULL, 10);

            if (n > 128)
                n -= 128;
            if (n > 0 && n < NSIGNALS) {
                printf("%s\n", names[n]);
                continue;
            }
        } else {
            int n = sig_number(argv[i]);

            if (n > 0) {
                printf("%d\n", n);
                continue;
            }
        }
        fprintf(stderr, "kill: %s: invalid signal specification\n", argv[i]);
        ret = 1;
    }
    return ret;
}

int main(int argc, char **argv)
{
    int sig = SIGTERM, i = 1, ret = 0;

    if (argc < 2)
        usage();
    for (; i < argc && argv[i][0] == '-' && argv[i][1] != '\0'; i++) {
        const char *a = argv[i];

        if (strcmp(a, "--") == 0) {
            i++;
            break;
        }
        if (strcmp(a, "-l") == 0)
            return list(argc - i - 1, argv + i + 1, 0);
        if (strcmp(a, "-L") == 0)
            return list(argc - i - 1, argv + i + 1, 1);
        if (strcmp(a, "-s") == 0 || strcmp(a, "-n") == 0) {
            if (++i >= argc)
                usage();
            a = argv[i];
        } else {
            a++;
            /* "-1" alone with no further pids would be a process group: only a signal if pids follow */
        }
        sig = sig_number(a);
        if (sig < 0) {
            fprintf(stderr, "kill: %s: invalid signal specification\n", a);
            return 2;
        }
    }
    if (i >= argc)
        usage();
    for (; i < argc; i++) {
        char *end;
        long pid = strtol(argv[i], &end, 10);

        if (*argv[i] == '\0' || *end != '\0') {
            fprintf(stderr, "kill: %s: arguments must be process or job IDs\n", argv[i]);
            ret = 1;
            continue;
        }
        if (kill((pid_t) pid, sig) < 0) {
            fprintf(stderr, "kill: (%ld): %s\n", pid, strerror(errno));
            ret = 1;
        }
    }
    return ret;
}
