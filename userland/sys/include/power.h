/*
 * Shared code of reboot, poweroff, halt and shutdown.
 *
 * Convention with init (pid 1), as in BusyBox/sysvinit:
 *   reboot   -> SIGTERM
 *   poweroff -> SIGUSR2
 *   halt     -> SIGUSR1
 * init is expected to stop the services, kill the processes, sync and call
 * reboot(2). The signal is only sent when init catches it (the SigCgt mask
 * of /proc/1/status); otherwise, or with -f, the tool syncs and calls
 * reboot(2) itself, so an init without handlers is never killed.
 */
#ifndef POWER_H
#define POWER_H

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/reboot.h>

#include "sysutil.h"

enum power_action { PW_REBOOT, PW_POWEROFF, PW_HALT };

static const char *const power_names[] = {"reboot", "poweroff", "halt"};
static const int power_signals[] = {SIGTERM, SIGUSR2, SIGUSR1};
static const int power_cmds[] = {RB_AUTOBOOT, RB_POWER_OFF, RB_HALT_SYSTEM};

/* Does init catch sig? Reads "SigCgt:" (hex mask, bit sig-1) */
static SU_UNUSED int init_catches(int sig)
{
    char *text = read_file("/proc/1/status", NULL), val[64];
    int ret = 0;

    if (text != NULL && proc_key(text, "SigCgt", val, sizeof(val)) == 0)
        ret = (strtoull(val, NULL, 16) >> (sig - 1)) & 1;
    free(text);
    return ret;
}

static SU_UNUSED int power_now(enum power_action a, int force, int nosync)
{
    if (!force && init_catches(power_signals[a])) {
        if (kill(1, power_signals[a]) == 0)
            return 0;
        fprintf(stderr, "%s: can't signal init: %s\n", power_names[a], strerror(errno));
    }
    if (!nosync)
        sync();
    if (reboot(power_cmds[a]) < 0) {
        fprintf(stderr, "%s: %s\n", power_names[a], strerror(errno));
        return 1;
    }
    return 0;
}

static SU_UNUSED int power_main(int argc, char **argv, enum power_action a)
{
    int force = 0, nosync = 0, dry = 0;

    for (int i = 1; i < argc; i++) {
        const char *s = argv[i];

        if (strcmp(s, "--force") == 0) {
            force = 1;
            continue;
        }
        if (strcmp(s, "--no-sync") == 0) {
            nosync = 1;
            continue;
        }
        if (s[0] != '-' || s[1] == '\0')
            goto usage;
        for (s++; *s; s++)
            switch (*s) {
            case 'f': force = 1; break;
            case 'n': nosync = 1; break;
            case 'w': dry = 1; break;
            case 'd': case 'i': break;
            case 'p': if (a == PW_HALT) a = PW_POWEROFF; break;
            default: goto usage;
            }
    }
    if (dry)
        return 0;
    return power_now(a, force, nosync);
usage:
    fprintf(stderr, "Usage: %s [-f] [-n] [-w]%s\n"
                    "  -f  don't ask init: sync and %s right away\n"
                    "  -n  don't sync\n"
                    "  -w  do nothing (only for compatibility)\n",
            power_names[a], a == PW_HALT ? " [-p]" : "", power_names[a]);
    return 2;
}

#endif
