/*
 * Parser of /etc/sudoers. The subset of the real one that a single machine
 * needs (doc/users.md):
 *
 *   Defaults name=value, name+=value
 *   WHO[, WHO...] HOST = [(RUNAS)] [NOPASSWD:|PASSWD:] [!]COMMAND[, ...]
 *
 * Anything else is an error, and with an error sudo refuses to work: a rule
 * must never mean more than whoever wrote it thinks.
 */

#include <ctype.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "auth.h"

struct ctx {
    struct sudoers *s;
    struct sudo_rule **tail;
    const char *name;
    int line, errors;
    FILE *err;
};

static int fail(struct ctx *c, const char *what)
{
    fprintf(c->err, "%s:%d: %s\n", c->name, c->line, what);
    c->errors++;
    return -1;
}

static char *copy_n(const char *s, size_t n)
{
    char *r = strndup(s, n);

    if (!r)
        err(1, NULL);
    return r;
}

static char *skip(char *p)
{
    while (*p == ' ' || *p == '\t')
        p++;
    return p;
}

static void trim(char *s)
{
    size_t l = strlen(s);

    while (l > 0 && (s[l - 1] == ' ' || s[l - 1] == '\t') && (l < 2 || s[l - 2] != '\\'))
        s[--l] = 0;
}

/* Reads a word made of anything but blanks and the characters in stop */
static char *word(char **p, const char *stop)
{
    char *s = skip(*p), *e = s, *r;

    while (*e && *e != ' ' && *e != '\t' && !strchr(stop, *e))
        e++;
    r = copy_n(s, (size_t) (e - s));
    *p = skip(e);
    return r;
}

static int number(const char *s, int *out)
{
    char *end;
    long v = strtol(s, &end, 10);

    if (!*s || *end || v < -1 || v > 100000)
        return 0;
    *out = (int) v;
    return 1;
}

static int defaults(struct ctx *c, char *p)
{
    while (*(p = skip(p))) {
        char *name = word(&p, "=+,"), *val;
        int add = 0;

        if (*p == '+') {
            add = 1;
            p++;
        }
        if (*p != '=')
            return fail(c, "a setting must have a value");
        p = skip(p + 1);
        if (*p == '"') {
            char *e = strchr(++p, '"');

            if (!e)
                return fail(c, "unterminated string");
            val = copy_n(p, (size_t) (e - p));
            p = skip(e + 1);
        } else
            val = word(&p, ",");
        if (!strcmp(name, "env_keep")) {
            char *old = add ? c->s->env_keep : "", *new = malloc(strlen(old) + strlen(val) + 2);

            if (!new)
                err(1, NULL);
            sprintf(new, "%s %s", old, val);
            c->s->env_keep = new;
        } else if (add)
            return fail(c, "only env_keep can be extended with +=");
        else if (!strcmp(name, "secure_path")) {
            if (*val != '/')
                return fail(c, "secure_path must be made of absolute paths");
            c->s->path = val;
        } else if (!strcmp(name, "timestamp_timeout")) {
            if (!number(val, &c->s->timeout))
                return fail(c, "invalid timestamp_timeout");
        } else if (!strcmp(name, "passwd_tries")) {
            if (!number(val, &c->s->tries) || c->s->tries < 1)
                return fail(c, "invalid passwd_tries");
        } else
            return fail(c, "unknown setting");
        if (*p == ',')
            p++;
        else if (*p)
            return fail(c, "syntax error after a setting");
    }
    return 0;
}

static int valid_who(const char *w)
{
    if (*w == '#' || *w == '%')
        return w[1] != 0;
    /* Aliases, netgroups and negations are not supported */
    return *w && *w != '!' && *w != '+' && (!isupper((unsigned char) *w) || !strcmp(w, "ALL"));
}

/* Whether the list of hosts before the '=' includes this one, -1 on error */
static int hosts(struct ctx *c, char **p)
{
    char self[256] = "";
    int match = 0;

    gethostname(self, sizeof self - 1);
    for (;;) {
        char *h = word(p, ",=");

        if (!*h)
            return fail(c, "missing host");
        if (!strcmp(h, "ALL") || !strcasecmp(h, self))
            match = 1;
        if (**p != ',')
            return match;
        ++*p;
    }
}

static int runas_list(struct ctx *c, char **p, char **out)
{
    char *e = strchr(*p, ')'), *s = *p + 1, *o, *colon;

    if (!e)
        return fail(c, "missing )");
    s = copy_n(s, (size_t) (e - s));
    *p = skip(e + 1);
    /* Of (users:groups) only the users: there is no sudo -g */
    colon = strchr(s, ':');
    if (colon)
        *colon = 0;
    for (o = *out = s; *s; s++)
        if (*s != ' ' && *s != '\t')
            *o++ = *s;
    *o = 0;
    if (!**out)
        return fail(c, "nobody to run commands as");
    if (strchr(*out, '!'))
        return fail(c, "negations among the users to run commands as are not supported");
    return 0;
}

static int user_spec(struct ctx *c, char *p)
{
    char *who[32], *runas = NULL;
    int nwho = 0, nopasswd = 0, here, ncmd = 0;

    for (;;) {
        char *w = word(&p, ",");

        if (!valid_who(w))
            return fail(c, "invalid user or group (aliases are not supported)");
        if (nwho == 32)
            return fail(c, "too many users");
        who[nwho++] = w;
        if (*p != ',')
            break;
        p++;
    }
    here = hosts(c, &p);
    if (here < 0)
        return -1;
    if (*p != '=')
        return fail(c, "missing =");
    p++;
    for (;;) {
        char *cmd, *o;
        int negated = 0, i;

        p = skip(p);
        if (*p == '(' && runas_list(c, &p, &runas) < 0)
            return -1;
        while (isupper((unsigned char) *p)) {
            size_t l = strspn(p, "ABCDEFGHIJKLMNOPQRSTUVWXYZ_");

            if (p[l] != ':')
                break;
            if (!strncmp(p, "NOPASSWD:", 9))
                nopasswd = 1;
            else if (!strncmp(p, "PASSWD:", 7))
                nopasswd = 0;
            else
                return fail(c, "unknown tag");
            p = skip(p + l + 1);
        }
        while (*p == '!') {
            negated = !negated;
            p = skip(p + 1);
        }
        /* Up to the next comma that isn't escaped */
        cmd = o = copy_n(p, strlen(p));
        while (*p && *p != ',') {
            if (*p == '\\' && p[1] && strchr(",:=\\", p[1]))
                p++;
            else if (*p == '\\' && !p[1])
                return fail(c, "\\ at the end of a command");
            *o++ = *p++;
        }
        *o = 0;
        trim(cmd);
        if (!*cmd)
            return fail(c, "missing command");
        if (*cmd != '/' && strcmp(cmd, "ALL"))
            return fail(c, "commands must be absolute paths or ALL");
        ncmd++;
        for (i = 0; here && i < nwho; i++) {
            struct sudo_rule *r = calloc(1, sizeof *r);

            if (!r)
                err(1, NULL);
            r->who = who[i];
            r->runas = runas;
            r->command = cmd;
            r->negated = negated;
            r->nopasswd = nopasswd;
            *c->tail = r;
            c->tail = &r->next;
        }
        if (!*p)
            return ncmd ? 0 : fail(c, "missing command");
        p++;
    }
}

int sudoers_parse(struct sudoers *s, FILE *f, const char *name, FILE *errf)
{
    struct ctx c = { s, &s->rules, name, 0, 0, errf };
    char *line = NULL, *whole;
    size_t cap = 0;
    ssize_t n;

    s->rules = NULL;
    s->timeout = 15;
    s->tries = 3;
    s->path = PATH_LOGIN;
    s->env_keep = "";
    while ((n = getline(&line, &cap, f)) >= 0) {
        char *p, *hash;

        c.line++;
        whole = copy_n(line, (size_t) n);
        whole[strcspn(whole, "\n")] = 0;
        /* A backslash at the end continues the line */
        while ((n = (ssize_t) strlen(whole)) > 0 && whole[n - 1] == '\\' && getline(&line, &cap, f) >= 0) {
            c.line++;
            line[strcspn(line, "\n")] = 0;
            whole = realloc(whole, (size_t) n + strlen(line) + 2);
            if (!whole)
                err(1, NULL);
            strcpy(whole + n - 1, " ");
            strcat(whole, line);
        }
        /* # starts a comment, but #1000 is a user id */
        p = skip(whole);
        for (hash = p; (hash = strchr(hash, '#')); hash++)
            if (!isdigit((unsigned char) hash[1]) || (hash > whole && !strchr(" \t,(", hash[-1])) ) {
                *hash = 0;
                break;
            }
        trim(p);
        if (!*p)
            continue;
        if (*p == '@' || strstr(p, "_Alias"))
            fail(&c, "includes and aliases are not supported");
        else if (!strncmp(p, "Defaults", 8) && (p[8] == ' ' || p[8] == '\t'))
            defaults(&c, p + 8);
        else
            user_spec(&c, p);
    }
    if (ferror(f))
        fail(&c, strerror(errno));
    free(line);
    return c.errors;
}

FILE *sudoers_open(const char *path)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    struct stat st;

    if (fd < 0 || fstat(fd, &st) < 0) {
        warn("%s", path);
        return NULL;
    }
    if (!S_ISREG(st.st_mode))
        warnx("%s is not a regular file", path);
    else if (st.st_uid != 0)
        warnx("%s is owned by uid %u, should be 0", path, (unsigned) st.st_uid);
    else if ((st.st_mode & 022))
        warnx("%s can be written by others (mode %04o)", path, (unsigned) st.st_mode & 07777);
    else
        return fdopen(fd, "r");
    close(fd);
    return NULL;
}
