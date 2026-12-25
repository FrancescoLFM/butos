/* getopt, getopt_long, getopt_long_only */

#include <getopt.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../internal/libc.h"

char *optarg;
int optind = 1, opterr = 1, optopt, optreset;
static int optpos;  /* position inside a group of short options */

static void complain(const char *msg, const char *opt, size_t len)
{
    if (!opterr)
        return;
    fprintf(stderr, "%s: %s: %.*s\n", __progname, msg, (int) len, opt);
}

int getopt(int argc, char *const argv[], const char *opts)
{
    const char *arg, *p;
    int c;

    if (optreset || optind == 0) {
        optreset = 0;
        optind = 1;
        optpos = 0;
    }
    optarg = NULL;
    if (*opts == '+' || *opts == '-')
        opts++;
    if (optind >= argc || !argv[optind])
        return -1;
    arg = argv[optind];
    if (!optpos) {
        if (arg[0] != '-' || !arg[1])
            return -1;
        if (arg[1] == '-' && !arg[2]) {
            optind++;
            return -1;
        }
        optpos = 1;
    }
    c = (unsigned char) arg[optpos++];
    p = c == ':' ? NULL : strchr(opts, c);
    if (!arg[optpos]) {
        optind++;
        optpos = 0;
    }
    if (!p) {
        optopt = c;
        if (*opts != ':') {
            char ch = (char) c;
            complain("unrecognized option", &ch, 1);
        }
        return '?';
    }
    if (p[1] == ':') {
        if (p[2] == ':') {
            /* optional argument: only attached */
            if (optpos) {
                optarg = (char *) arg + optpos;
                optind++;
                optpos = 0;
            }
        } else if (optpos) {
            optarg = (char *) arg + optpos;
            optind++;
            optpos = 0;
        } else if (optind < argc) {
            optarg = argv[optind++];
        } else {
            optopt = c;
            if (*opts == ':')
                return ':';
            {
                char ch = (char) c;
                complain("option requires an argument", &ch, 1);
            }
            return '?';
        }
    }
    return c;
}

/* Moves argv[src] to position dst, shifting the elements in between */
static void permute(char *const *argv, int dst, int src)
{
    char **av = (char **) argv;
    char *t = av[src];
    int i;

    for (i = src; i > dst; i--)
        av[i] = av[i - 1];
    av[dst] = t;
}

static int long_core(int argc, char *const argv[], const char *opts,
                     const struct option *lo, int *idx, int longonly)
{
    const char *arg;
    int colon = 0;

    if (optreset || optind == 0) {
        optreset = 0;
        optind = 1;
        optpos = 0;
    }
    optarg = NULL;
    if (optind >= argc || !argv[optind])
        return -1;
    if (*opts == '+' || *opts == '-')
        opts++;
    colon = *opts == ':';
    arg = argv[optind];
    if (!optpos && arg[0] == '-' && (arg[1] == '-' || (longonly && arg[1] && arg[1] != '-'))) {
        const char *name = arg + (arg[1] == '-' ? 2 : 1);
        const char *eq;
        size_t nlen;
        int i, match = -1, ambiguous = 0;

        if (!*name && arg[1] == '-') {
            optind++;
            return -1;
        }
        eq = strchr(name, '=');
        nlen = eq ? (size_t) (eq - name) : strlen(name);
        for (i = 0; lo[i].name; i++) {
            if (strncmp(lo[i].name, name, nlen))
                continue;
            if (strlen(lo[i].name) == nlen) {
                match = i;
                ambiguous = 0;
                break;
            }
            if (match < 0)
                match = i;
            else
                ambiguous = 1;
        }
        if (match < 0 && longonly && arg[1] != '-')
            return getopt(argc, argv, opts - (opts[-1] == '+' || opts[-1] == '-' ? 1 : 0));
        if (match < 0 || ambiguous) {
            optind++;
            optopt = 0;
            complain(ambiguous ? "ambiguous option" : "unrecognized option", arg, strlen(arg));
            return '?';
        }
        optind++;
        if (idx)
            *idx = match;
        if (lo[match].has_arg == no_argument && eq) {
            optopt = lo[match].val;
            complain("option doesn't allow an argument", lo[match].name, strlen(lo[match].name));
            return '?';
        }
        if (lo[match].has_arg != no_argument) {
            if (eq)
                optarg = (char *) eq + 1;
            else if (lo[match].has_arg == required_argument) {
                if (optind < argc)
                    optarg = argv[optind++];
                else {
                    optopt = lo[match].val;
                    if (colon)
                        return ':';
                    complain("option requires an argument", lo[match].name, strlen(lo[match].name));
                    return '?';
                }
            }
        }
        if (lo[match].flag) {
            *lo[match].flag = lo[match].val;
            return 0;
        }
        return lo[match].val;
    }
    return getopt(argc, argv, opts);
}

static int long_permute(int argc, char *const argv[], const char *opts,
                        const struct option *lo, int *idx, int longonly)
{
    int skipped, resumed, r, cnt, i;

    if (optreset || optind == 0) {
        optreset = 0;
        optind = 1;
        optpos = 0;
    }
    if (*opts == '+' || *opts == '-' || getenv("POSIXLY_CORRECT"))
        return long_core(argc, argv, opts, lo, idx, longonly);
    if (optpos)
        return long_core(argc, argv, opts, lo, idx, longonly);
    /* skip non-options, then move the option found in front of them */
    skipped = optind;
    for (i = optind; ; i++) {
        if (i >= argc || !argv[i])
            return -1;
        if (argv[i][0] == '-' && argv[i][1])
            break;
    }
    optind = i;
    resumed = optind;
    r = long_core(argc, argv, opts, lo, idx, longonly);
    if (resumed > skipped) {
        /* move the consumed elements (and a partially read option group) */
        cnt = (optind - resumed) + (optpos ? 1 : 0);
        for (i = 0; i < cnt; i++)
            permute(argv, skipped + i, resumed + i);
        optind = skipped + (optind - resumed);
    }
    return r;
}

int getopt_long(int argc, char *const argv[], const char *opts, const struct option *lo, int *idx)
{
    return long_permute(argc, argv, opts, lo, idx, 0);
}

int getopt_long_only(int argc, char *const argv[], const char *opts, const struct option *lo, int *idx)
{
    return long_permute(argc, argv, opts, lo, idx, 1);
}
