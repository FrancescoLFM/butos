/*
 * shutdown - bring the system down
 *
 *   shutdown [-r | -h | -P | -H] [-f] [time] [message...]
 *
 * time is "now", "+minutes" or "hh:mm" (UTC); the default action is
 * poweroff (-h/-P), -r reboots, -H halts. The message is written to the
 * console. Ctrl+C cancels while waiting.
 */
#include <time.h>

#include "power.h"

static void usage(void)
{
    fprintf(stderr, "Usage: shutdown [-r|-h|-P|-H] [-f] [now|+minutes|hh:mm] [message]\n");
    exit(2);
}

int main(int argc, char **argv)
{
    enum power_action a = PW_POWEROFF;
    int force = 0, i;
    long delay = 0;
    FILE *con;

    for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
        for (const char *s = argv[i] + 1; *s; s++)
            switch (*s) {
            case 'r': a = PW_REBOOT; break;
            case 'h': case 'P': a = PW_POWEROFF; break;
            case 'H': a = PW_HALT; break;
            case 'f': force = 1; break;
            case 'k': case 'c': break;
            default: usage();
            }
    if (i < argc) {
        const char *t = argv[i];

        if (strcmp(t, "now") == 0) {
            i++;
        } else if (t[0] == '+') {
            delay = strtol(t + 1, NULL, 10) * 60;
            i++;
        } else if (strchr(t, ':') != NULL) {
            int hh = 0, mm = 0;
            time_t now = time(NULL);
            struct tm tm;

            if (sscanf(t, "%d:%d", &hh, &mm) != 2)
                usage();
            gmtime_r(&now, &tm);
            delay = ((hh * 60 + mm) - (tm.tm_hour * 60 + tm.tm_min)) * 60L - tm.tm_sec;
            if (delay < 0)
                delay += 86400;
            i++;
        }
    }
    con = fopen("/dev/console", "w");
    if (con == NULL)
        con = stderr;
    if (delay)
        fprintf(con, "\nThe system is going down for %s in %ld seconds!\n", power_names[a], delay);
    else
        fprintf(con, "\nThe system is going down for %s NOW!\n", power_names[a]);
    for (; i < argc; i++)
        fprintf(con, "%s%s", argv[i], i + 1 < argc ? " " : "\n");
    fflush(con);
    if (delay > 0)
        sleep((unsigned) delay);
    return power_now(a, force, 0);
}
