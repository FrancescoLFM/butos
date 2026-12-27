/* Signals and traps */
#include "sh.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <ctype.h>
#include <strings.h>

static char *traps[NSIGS];          /* NULL: default, "": ignored, else a command */
static volatile int pending[NSIGS];
volatile int pending_signals;
volatile int sigint_pending;
int last_trapped_signal;
int in_trap;
static int interactive_signals;

static const struct {
    const char *name;
    int num;
} signames[] = {
    { "HUP", SIGHUP }, { "INT", SIGINT }, { "QUIT", SIGQUIT }, { "ILL", SIGILL },
    { "TRAP", SIGTRAP }, { "ABRT", SIGABRT }, { "BUS", SIGBUS }, { "FPE", SIGFPE },
    { "KILL", SIGKILL }, { "USR1", SIGUSR1 }, { "SEGV", SIGSEGV }, { "USR2", SIGUSR2 },
    { "PIPE", SIGPIPE }, { "ALRM", SIGALRM }, { "TERM", SIGTERM }, { "STKFLT", 16 },
    { "CHLD", SIGCHLD }, { "CONT", SIGCONT }, { "STOP", SIGSTOP }, { "TSTP", SIGTSTP },
    { "TTIN", SIGTTIN }, { "TTOU", SIGTTOU }, { "URG", SIGURG }, { "XCPU", SIGXCPU },
    { "XFSZ", SIGXFSZ }, { "VTALRM", SIGVTALRM }, { "PROF", SIGPROF }, { "WINCH", SIGWINCH },
    { "IO", SIGIO }, { "PWR", 30 }, { "SYS", SIGSYS },
};
#define NSIGNAMES ((int) (sizeof(signames) / sizeof(signames[0])))

const char *sig_name(int sig)
{
    if (sig == 0)
        return "EXIT";
    for (int i = 0; i < NSIGNAMES; i++)
        if (signames[i].num == sig)
            return signames[i].name;
    return NULL;
}

int sig_number(const char *name)
{
    if (isdigit((unsigned char) name[0])) {
        int n = atoi(name);

        return n >= 0 && n < NSIGS ? n : -1;
    }
    if (strcasecmp(name, "EXIT") == 0)
        return 0;
    if (strncasecmp(name, "SIG", 3) == 0)
        name += 3;
    for (int i = 0; i < NSIGNAMES; i++)
        if (strcasecmp(name, signames[i].name) == 0)
            return signames[i].num;
    return -1;
}

static void on_signal(int sig)
{
    if (sig > 0 && sig < NSIGS)
        pending[sig] = 1;
    if (sig == SIGINT)
        sigint_pending = 1;
    last_trapped_signal = sig;
    pending_signals = 1;
}

static void set_handler(int sig, void (*h)(int))
{
    struct sigaction sa;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = h;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;    /* no SA_RESTART: wait and read see EINTR */
    sigaction(sig, &sa, NULL);
}

/* What the shell does with sig when no trap is set */
static void default_disposition(int sig)
{
    if (interactive_signals) {
        if (sig == SIGINT) {
            set_handler(SIGINT, on_signal);
            return;
        }
        if (sig == SIGQUIT || sig == SIGTERM) {
            set_handler(sig, SIG_IGN);
            return;
        }
        if (jobctl && (sig == SIGTSTP || sig == SIGTTIN || sig == SIGTTOU)) {
            set_handler(sig, SIG_IGN);
            return;
        }
    }
    set_handler(sig, SIG_DFL);
}

int trap_set(int sig, const char *action)
{
    if (sig < 0 || sig >= NSIGS || sig == SIGKILL || sig == SIGSTOP)
        return -1;
    free(traps[sig]);
    traps[sig] = action != NULL ? xstrdup(action) : NULL;
    if (sig == 0)
        return 0;
    if (action == NULL)
        default_disposition(sig);
    else if (*action == '\0')
        set_handler(sig, SIG_IGN);
    else
        set_handler(sig, on_signal);
    return 0;
}

const char *trap_action(int sig)
{
    return sig >= 0 && sig < NSIGS ? traps[sig] : NULL;
}

void traps_init(void)
{
}

void signals_interactive(int on)
{
    interactive_signals = on;
    if (on) {
        if (traps[SIGINT] == NULL)
            default_disposition(SIGINT);
        if (traps[SIGQUIT] == NULL)
            default_disposition(SIGQUIT);
        if (traps[SIGTERM] == NULL)
            default_disposition(SIGTERM);
    }
}

void signals_child_default(int bg)
{
    static const int sigs[] = { SIGINT, SIGQUIT, SIGTERM, SIGTSTP, SIGTTIN, SIGTTOU };

    interactive_signals = 0;
    for (size_t i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++) {
        int s = sigs[i];

        if (traps[s] != NULL && traps[s][0] == '\0')
            continue;   /* ignored by trap: stays ignored */
        set_handler(s, SIG_DFL);
    }
    if (bg) {
        set_handler(SIGINT, SIG_IGN);
        set_handler(SIGQUIT, SIG_IGN);
    }
}

void traps_reset_subshell(void)
{
    free(traps[0]);
    traps[0] = NULL;
    for (int s = 1; s < NSIGS; s++) {
        if (traps[s] != NULL && traps[s][0] != '\0') {
            free(traps[s]);
            traps[s] = NULL;
            set_handler(s, SIG_DFL);
        }
        pending[s] = 0;
    }
    pending_signals = 0;
    sigint_pending = 0;
}

void traps_run_pending(void)
{
    if (in_trap || !pending_signals)
        return;
    pending_signals = 0;
    in_trap = 1;
    for (int s = 1; s < NSIGS; s++) {
        if (!pending[s])
            continue;
        pending[s] = 0;
        if (traps[s] != NULL && traps[s][0] != '\0') {
            int saved = laststatus, saved_skip = evalskip;
            char *cmd = xstrdup(traps[s]);

            if (s == SIGINT)
                sigint_pending = 0;
            evalskip = 0;
            eval_string(cmd, 0);
            free(cmd);
            laststatus = saved;
            if (evalskip == 0)
                evalskip = saved_skip;
        } else if (s == SIGINT) {
            /* interactive SIGINT: check_interrupt aborts */
            sigint_pending = 1;
            pending_signals = 1;
        }
    }
    in_trap = 0;
    if (sigint_pending)
        check_interrupt();
}

void check_interrupt(void)
{
    if (sigint_pending && traps[SIGINT] == NULL && interactive_signals && in_subshell == 0) {
        sigint_pending = 0;
        pending[SIGINT] = 0;
        outc(&out2, '\n');
        sh_abort(130);
    }
}

void run_exit_trap(void)
{
    char *cmd = traps[0];

    if (cmd == NULL)
        return;
    traps[0] = NULL;
    if (*cmd != '\0') {
        int saved = laststatus;

        evalskip = 0;
        eval_string(cmd, 0);
        laststatus = saved;
    }
    free(cmd);
}

void traps_list(void)
{
    for (int s = 0; s < NSIGS; s++) {
        if (traps[s] == NULL)
            continue;
        outs(&out1, "trap -- ");
        outquoted(&out1, traps[s]);
        outfmt(&out1, " %s\n", sig_name(s) ? sig_name(s) : "?");
    }
}
