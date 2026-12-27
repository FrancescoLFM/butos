/*
 * sudo [-n] [-S] [-u user] [-s | -i] [NAME=value...] [command [argument...]]
 * sudo -l | -v | -k
 *
 * Runs a command as another user (root by default) if /etc/sudoers says so,
 * after asking the password of whoever runs it. The password is good for some
 * minutes in the same session of the same terminal (/run/sudo).
 *
 * -u user  as this user (name or #uid)       -l  list what is allowed
 * -s       a shell                           -v  only renew the password
 * -i       a login shell of the user         -k  forget it (alone, or for a command)
 * -n       fail instead of asking            -S  read it from the standard input
 */

#include <ctype.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <grp.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include "auth.h"

#define TICKETS "/run/sudo"

extern char **environ;

static struct sudoers conf;
static struct passwd *me;

static void usage(void)
{
    fprintf(stderr, "usage: sudo [-knS] [-u user] [-s | -i] [NAME=value...] [command [argument...]]\n"
                    "       sudo -l | -v | -k\n");
    exit(1);
}

/* ---- rules ---- */

static int in_group(const char *name)
{
    gid_t groups[NGROUPS_MAX];
    struct group *g = *name == '#' ? NULL : getgrnam(name);
    int n = NGROUPS_MAX, i;
    gid_t gid = *name == '#' ? (gid_t) strtoul(name + 1, NULL, 10) : g ? g->gr_gid : (gid_t) -1;

    if (gid == (gid_t) -1)
        return 0;
    if (getgrouplist(me->pw_name, me->pw_gid, groups, &n) < 0)
        n = NGROUPS_MAX;
    for (i = 0; i < n; i++)
        if (groups[i] == gid)
            return 1;
    return 0;
}

static int is_user(const char *who, const struct passwd *pw)
{
    char *end;

    if (*who == '#')
        return strtoul(who + 1, &end, 10) == pw->pw_uid && !*end;
    return !strcmp(who, "ALL") || !strcmp(who, pw->pw_name);
}

static int about_me(const struct sudo_rule *r)
{
    return *r->who == '%' ? in_group(r->who + 1) : is_user(r->who, me);
}

static int runas_ok(const struct sudo_rule *r, const struct passwd *target)
{
    char *list, *u;

    if (!r->runas)
        return target->pw_uid == 0;
    list = strdup(r->runas);
    if (!list)
        err(1, NULL);
    for (u = strtok(list, ","); u; u = strtok(NULL, ","))
        if (is_user(u, target))
            return 1;
    return 0;
}

/* path is canonical, args the arguments joined by spaces */
static int command_ok(const char *pattern, const char *path, const char *args)
{
    char *file, *want, real[PATH_MAX];
    size_t l;

    if (!strcmp(pattern, "ALL"))
        return 1;
    l = strcspn(pattern, " \t");
    file = strndup(pattern, l);
    if (!file)
        err(1, NULL);
    want = (char *) pattern + l + strspn(pattern + l, " \t");
    if (file[l - 1] == '/') {
        /* Whatever is in a directory, not below it */
        const char *slash = strrchr(path, '/');

        if (!realpath(file, real))
            return 0;
        l = strlen(real);
        if ((size_t) (slash - path) != l || strncmp(path, real, l))
            return 0;
    } else if (strpbrk(file, "*?[")) {
        if (fnmatch(file, path, FNM_PATHNAME))
            return 0;
    } else if (strcmp(file, path) && (!realpath(file, real) || strcmp(real, path)))
        return 0;
    /* Without arguments in the rule any will do, "" allows none */
    if (!*want)
        return 1;
    if (!strcmp(want, "\"\""))
        return !*args;
    return !fnmatch(want, args, 0);
}

/* The last rule that is about this command, NULL if none allows it */
static const struct sudo_rule *find_rule(const struct passwd *target, const char *path, const char *args)
{
    const struct sudo_rule *r, *found = NULL;

    for (r = conf.rules; r; r = r->next)
        if (about_me(r) && runas_ok(r, target) && command_ok(r->command, path, args))
            found = r;
    return found && !found->negated ? found : NULL;
}

static int list_rules(void)
{
    const struct sudo_rule *r;
    int n = 0;

    for (r = conf.rules; r; r = r->next) {
        if (!about_me(r))
            continue;
        if (!n++)
            printf("%s may run the following commands:\n", me->pw_name);
        printf("    (%s) %s%s%s\n", r->runas ? r->runas : "root", r->nopasswd ? "NOPASSWD: " : "",
               r->negated ? "!" : "", r->command);
    }
    if (!n)
        printf("%s may not run sudo.\n", me->pw_name);
    return !n;
}

/* ---- tickets: when the password was last given, for each user and session ---- */

struct ticket {
    long when;                  /* monotonic clock */
    unsigned long started;      /* of the session leader: its pid may be reused */
    pid_t sid;
    unsigned tty;
};

/* What identifies the session; 0 if it can't be known: then tickets aren't used */
static int this_session(struct ticket *t)
{
    char path[48], buf[512], *p;
    struct timespec now;
    FILE *f;
    int i;

    memset(t, 0, sizeof *t);
    clock_gettime(CLOCK_MONOTONIC, &now);
    t->when = (long) now.tv_sec;
    t->sid = getsid(0);
    snprintf(path, sizeof path, "/proc/%d/stat", (int) t->sid);
    f = fopen(path, "re");
    if (!f)
        return 0;
    p = fgets(buf, sizeof buf, f);
    fclose(f);
    /* The name may contain anything, parentheses included */
    p = p ? strrchr(buf, ')') : NULL;
    if (!p)
        return 0;
    /* Fields from 3 on: 7 is the terminal, 22 the start time */
    for (i = 2; i < 22; i++) {
        p = strchr(p, ' ');
        if (!p)
            return 0;
        p++;
        if (i + 1 == 7)
            t->tty = (unsigned) strtoul(p, NULL, 10);
    }
    t->started = strtoul(p, NULL, 10);
    return 1;
}

static void ticket_path(char *path, size_t size, const struct ticket *t)
{
    snprintf(path, size, TICKETS "/%u-%d", (unsigned) me->pw_uid, (int) t->sid);
}

/* The directory must be root's and closed to everybody else */
static int tickets_safe(int create)
{
    struct stat st;

    if (create)
        mkdir(TICKETS, 0700);
    return lstat(TICKETS, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == 0 && !(st.st_mode & 077);
}

static int ticket_valid(void)
{
    struct ticket now, t;
    char path[64];
    int fd, ok;

    if (conf.timeout == 0 || !this_session(&now) || !tickets_safe(0))
        return 0;
    ticket_path(path, sizeof path, &now);
    fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return 0;
    ok = read(fd, &t, sizeof t) == sizeof t;
    close(fd);
    return ok && t.sid == now.sid && t.tty == now.tty && t.started == now.started && t.when <= now.when &&
           (conf.timeout < 0 || now.when - t.when < conf.timeout * 60L);
}

static void ticket_renew(void)
{
    struct ticket t;
    char path[64];
    int fd;

    if (conf.timeout == 0 || !this_session(&t) || !tickets_safe(1))
        return;
    ticket_path(path, sizeof path, &t);
    unlink(path);
    fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return;
    if (write(fd, &t, sizeof t) != sizeof t)
        unlink(path);
    close(fd);
}

static void ticket_forget(void)
{
    struct ticket t;
    char path[64];

    if (this_session(&t) && tickets_safe(0)) {
        ticket_path(path, sizeof path, &t);
        unlink(path);
    }
}

static void authenticate(int use_stdin, int never_ask)
{
    char prompt[96];
    int i;

    if (never_ask)
        errx(1, "a password is required");
    if (auth_state(me) != AUTH_SET)
        errx(1, "%s has no usable password: set one with passwd", me->pw_name);
    snprintf(prompt, sizeof prompt, "[sudo] password for %s: ", me->pw_name);
    for (i = 0; i < conf.tries; i++) {
        const char *p = auth_read_password(prompt, use_stdin, 300);

        if (!p)
            break;
        if (auth_check(me, p)) {
            explicit_bzero((char *) p, strlen(p));
            return;
        }
        sleep(2);
        fprintf(stderr, "Sorry, try again.\n");
    }
    auth_log("%s on %s: FAILED password", me->pw_name, auth_tty());
    errx(1, "no correct password given");
}

/* ---- the command ---- */

/* Canonical path of a program, NULL if there is none */
static char *resolve(const char *name)
{
    static char real[PATH_MAX];
    struct stat st;
    char *dirs, *d;

    if (strchr(name, '/'))
        return realpath(name, real) && stat(real, &st) == 0 && S_ISREG(st.st_mode) ? real : NULL;
    dirs = strdup(conf.path);
    if (!dirs)
        err(1, NULL);
    for (d = strtok(dirs, ":"); d; d = strtok(NULL, ":")) {
        char path[PATH_MAX];

        snprintf(path, sizeof path, "%s/%s", d, name);
        if (*d == '/' && stat(path, &st) == 0 && S_ISREG(st.st_mode) && (st.st_mode & 0111) && realpath(path, real))
            return real;
    }
    return NULL;
}

static char *join(char *const argv[])
{
    size_t n = 1;
    char *s;
    int i;

    for (i = 0; argv[i]; i++)
        n += strlen(argv[i]) + 1;
    s = malloc(n);
    if (!s)
        err(1, NULL);
    *s = 0;
    for (i = 0; argv[i]; i++)
        strcat(strcat(s, i ? " " : ""), argv[i]);
    return s;
}

static int is_assignment(const char *s)
{
    size_t n = 0;

    if (!isalpha((unsigned char) *s) && *s != '_')
        return 0;
    while (isalnum((unsigned char) s[n]) || s[n] == '_')
        n++;
    return s[n] == '=';
}

/* The variables of env_keep, saved before the environment is rebuilt */
static void new_environment(const struct passwd *target, const char *command, char *const vars[], int nvars)
{
    char *names = strdup(conf.env_keep), *save[32][2], *n, id[16];
    int saved = 0, i;

    if (!names)
        err(1, NULL);
    for (n = strtok(names, " \t"); n && saved < 32; n = strtok(NULL, " \t")) {
        const char *v = getenv(n);

        if (!v)
            continue;
        save[saved][0] = n;
        save[saved][1] = strdup(v);
        if (!save[saved++][1])
            err(1, NULL);
    }
    auth_new_env(target);
    setenv("PATH", conf.path, 1);
    setenv("SUDO_COMMAND", command, 1);
    setenv("SUDO_USER", me->pw_name, 1);
    snprintf(id, sizeof id, "%u", (unsigned) me->pw_uid);
    setenv("SUDO_UID", id, 1);
    snprintf(id, sizeof id, "%u", (unsigned) me->pw_gid);
    setenv("SUDO_GID", id, 1);
    for (i = 0; i < saved; i++)
        setenv(save[i][0], save[i][1], 1);
    for (i = 0; i < nvars; i++)
        putenv(vars[i]);
}

int main(int argc, char *argv[])
{
    const char *user = "root";
    int c, shell = 0, login = 0, list = 0, validate = 0, forget = 0, never = 0, use_stdin = 0, fd, nvars = 0;
    char **vars, **args, *path, *line, *whole, *shargs[3] = { NULL };
    const struct sudo_rule *rule;
    struct passwd *target;
    FILE *f;

    while ((c = getopt(argc, argv, "+u:silvknS")) != -1) {
        switch (c) {
        case 'u': user = optarg; break;
        case 's': shell = 1; break;
        case 'i': shell = login = 1; break;
        case 'l': list = 1; break;
        case 'v': validate = 1; break;
        case 'k': forget = 1; break;
        case 'n': never = 1; break;
        case 'S': use_stdin = 1; break;
        default: usage();
        }
    }
    vars = argv + optind;
    while (vars[nvars] && is_assignment(vars[nvars]))
        nvars++;
    args = vars + nvars;
    if (list + validate + shell > 1 || ((list || validate) && (*args || nvars)))
        usage();
    if (geteuid() != 0)
        errx(1, "this program must be set-user-ID root");
    me = auth_whoami();
    umask(umask(0) | 022);
    /* Descriptors of the caller are nothing the command should find */
    for (fd = 3; fd < OPEN_MAX; fd++)
        close(fd);
    /* Suspending or killing it must not leave things half done */
    signal(SIGPIPE, SIG_IGN);

    if (forget && !*args && !shell && !list && !validate) {
        ticket_forget();
        return 0;
    }
    if (!*args && !shell && !list && !validate)
        usage();

    f = sudoers_open(PATH_SUDOERS);
    if (!f)
        return 1;
    if (sudoers_parse(&conf, f, PATH_SUDOERS, stderr))
        errx(1, "errors in %s: correct them with visudo", PATH_SUDOERS);
    fclose(f);

    if (*user == '#') {
        char *end;
        unsigned long uid = strtoul(user + 1, &end, 10);

        target = isdigit((unsigned char) user[1]) && !*end && uid < UINT_MAX ? getpwuid((uid_t) uid) : NULL;
    } else
        target = getpwnam(user);
    if (!target)
        errx(1, "unknown user %s", user);
    target = auth_copy_pw(target);

    if (list || validate) {
        for (rule = conf.rules; rule && !about_me(rule); rule = rule->next)
            ;
        if (me->pw_uid != 0 && !(ticket_valid() && !forget)) {
            authenticate(use_stdin, never);
            if (rule)
                ticket_renew();
        } else if (validate && me->pw_uid != 0)
            ticket_renew();
        if (list)
            return list_rules();
        if (!rule && me->pw_uid != 0)
            errx(1, "%s may not run sudo", me->pw_name);
        return 0;
    }

    if (shell) {
        const char *sh = login || !getenv("SHELL") ? target->pw_shell : getenv("SHELL");

        path = resolve(sh);
        if (!path)
            errx(1, "%s: no such program", sh);
        if (*args) {
            shargs[0] = "-c";
            shargs[1] = join(args);
        }
        args = shargs;
    } else {
        path = resolve(*args);
        if (!path)
            errx(127, "%s: command not found", *args);
        args++;
    }
    path = strdup(path);
    line = join(args);
    whole = malloc(strlen(path) + strlen(line) + 2);
    if (!path || !whole)
        err(1, NULL);
    sprintf(whole, "%s%s%s", path, *line ? " " : "", line);

    rule = find_rule(target, path, line);
    if (me->pw_uid != 0) {
        /* Without a rule the password is asked all the same: what is allowed is not for everybody to see */
        if (!rule || (!rule->nopasswd && (forget || !ticket_valid())))
            authenticate(use_stdin, never);
        if (!rule) {
            auth_log("%s on %s: NOT ALLOWED as %s: %s", me->pw_name, auth_tty(), target->pw_name, whole);
            errx(1, "%s may not run '%s' as %s (this has been logged)", me->pw_name, whole, target->pw_name);
        }
        if (nvars && strcmp(rule->command, "ALL"))
            errx(1, "you may not set the environment of this command");
        if (!rule->nopasswd && !forget)
            ticket_renew();
    }
    auth_log("%s on %s as %s: %s", me->pw_name, auth_tty(), target->pw_name, whole);

    new_environment(target, whole, vars, nvars);
    signal(SIGPIPE, SIG_DFL);
    auth_become(target);
    if (login && chdir(target->pw_dir) < 0)
        warn("%s", target->pw_dir);
    if (shell)
        auth_exec_shell(path, login, args);
    /* args - 1 is the command as it was typed, its argv[0] */
    execv(path, args - 1);
    err(errno == ENOENT ? 127 : 126, "%s", path);
}
