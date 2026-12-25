/* User and group database: /etc/passwd and /etc/group, root built in */

#include <pwd.h>
#include <grp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

/* ---- passwd ---- */

static FILE *pw_file;
static int pw_builtin_done;
static struct passwd pw_ent;
static char pw_line[512];

static char *field(char **s)
{
    char *start = *s, *end = strchr(start, ':');
    if (end) {
        *end = 0;
        *s = end + 1;
    } else
        *s = start + strlen(start);
    return start;
}

static int parse_pw(char *line, struct passwd *pw)
{
    char *s = line, *nl = strchr(line, '\n');

    if (nl)
        *nl = 0;
    if (!*line || *line == '#')
        return 0;
    pw->pw_name = field(&s);
    pw->pw_passwd = field(&s);
    pw->pw_uid = (uid_t) strtoul(field(&s), NULL, 10);
    pw->pw_gid = (gid_t) strtoul(field(&s), NULL, 10);
    pw->pw_gecos = field(&s);
    pw->pw_dir = field(&s);
    pw->pw_shell = field(&s);
    if (!*pw->pw_dir)
        pw->pw_dir = "/";
    if (!*pw->pw_shell)
        pw->pw_shell = "/bin/sh";
    return 1;
}

static struct passwd *builtin_root(struct passwd *pw)
{
    static char name[] = "root", pass[] = "x", gecos[] = "root", dir[] = "/root", shell[] = "/bin/sh";
    pw->pw_name = name;
    pw->pw_passwd = pass;
    pw->pw_uid = 0;
    pw->pw_gid = 0;
    pw->pw_gecos = gecos;
    pw->pw_dir = dir;
    pw->pw_shell = shell;
    return pw;
}

void setpwent(void)
{
    if (pw_file)
        rewind(pw_file);
    pw_builtin_done = 0;
}

void endpwent(void)
{
    if (pw_file)
        fclose(pw_file);
    pw_file = NULL;
    pw_builtin_done = 0;
}

struct passwd *getpwent(void)
{
    if (!pw_file && !pw_builtin_done) {
        pw_file = fopen("/etc/passwd", "re");
        if (!pw_file) {
            pw_builtin_done = 1;
            return builtin_root(&pw_ent);
        }
    }
    if (!pw_file)
        return NULL;
    while (fgets(pw_line, sizeof pw_line, pw_file))
        if (parse_pw(pw_line, &pw_ent))
            return &pw_ent;
    return NULL;
}

/* Looks an entry up by name or uid; copies strings into buf */
static int pw_lookup(const char *name, uid_t uid, struct passwd *pw, char *buf, size_t size,
                     struct passwd **res)
{
    FILE *f = fopen("/etc/passwd", "re");
    char line[512];
    struct passwd tmp;
    int found = 0;

    *res = NULL;
    if (f) {
        while (fgets(line, sizeof line, f)) {
            if (!parse_pw(line, &tmp))
                continue;
            if (name ? !strcmp(tmp.pw_name, name) : tmp.pw_uid == uid) {
                found = 1;
                break;
            }
        }
        fclose(f);
    }
    if (!found) {
        builtin_root(&tmp);
        if (name ? strcmp(name, "root") : uid != 0)
            return 0;
    }
    {
        const char *src[5] = { tmp.pw_name, tmp.pw_passwd, tmp.pw_gecos, tmp.pw_dir, tmp.pw_shell };
        char **dst[5] = { &pw->pw_name, &pw->pw_passwd, &pw->pw_gecos, &pw->pw_dir, &pw->pw_shell };
        size_t used = 0;
        int i;
        for (i = 0; i < 5; i++) {
            size_t l = strlen(src[i]) + 1;
            if (used + l > size)
                return ERANGE;
            memcpy(buf + used, src[i], l);
            *dst[i] = buf + used;
            used += l;
        }
    }
    pw->pw_uid = tmp.pw_uid;
    pw->pw_gid = tmp.pw_gid;
    *res = pw;
    return 0;
}

int getpwnam_r(const char *name, struct passwd *pw, char *buf, size_t size, struct passwd **res)
{
    return pw_lookup(name, 0, pw, buf, size, res);
}

int getpwuid_r(uid_t uid, struct passwd *pw, char *buf, size_t size, struct passwd **res)
{
    return pw_lookup(NULL, uid, pw, buf, size, res);
}

struct passwd *getpwnam(const char *name)
{
    static struct passwd pw;
    static char buf[512];
    struct passwd *res;
    int e = getpwnam_r(name, &pw, buf, sizeof buf, &res);
    if (e)
        errno = e;
    return res;
}

struct passwd *getpwuid(uid_t uid)
{
    static struct passwd pw;
    static char buf[512];
    struct passwd *res;
    int e = getpwuid_r(uid, &pw, buf, sizeof buf, &res);
    if (e)
        errno = e;
    return res;
}

/* ---- group ---- */

#define MAXMEM 32

static FILE *gr_file;
static int gr_builtin_done;
static struct group gr_ent;
static char gr_line[1024];
static char *gr_mem[MAXMEM + 1];

static int parse_gr(char *line, struct group *gr, char **mem)
{
    char *s = line, *nl = strchr(line, '\n'), *m;
    int n = 0;

    if (nl)
        *nl = 0;
    if (!*line || *line == '#')
        return 0;
    gr->gr_name = field(&s);
    gr->gr_passwd = field(&s);
    gr->gr_gid = (gid_t) strtoul(field(&s), NULL, 10);
    m = field(&s);
    while (*m && n < MAXMEM) {
        mem[n++] = m;
        m = strchr(m, ',');
        if (!m)
            break;
        *m++ = 0;
    }
    mem[n] = NULL;
    gr->gr_mem = mem;
    return 1;
}

static struct group *builtin_group(struct group *gr, char **mem)
{
    static char name[] = "root", pass[] = "x", member[] = "root";
    gr->gr_name = name;
    gr->gr_passwd = pass;
    gr->gr_gid = 0;
    mem[0] = member;
    mem[1] = NULL;
    gr->gr_mem = mem;
    return gr;
}

void setgrent(void)
{
    if (gr_file)
        rewind(gr_file);
    gr_builtin_done = 0;
}

void endgrent(void)
{
    if (gr_file)
        fclose(gr_file);
    gr_file = NULL;
    gr_builtin_done = 0;
}

struct group *getgrent(void)
{
    if (!gr_file && !gr_builtin_done) {
        gr_file = fopen("/etc/group", "re");
        if (!gr_file) {
            gr_builtin_done = 1;
            return builtin_group(&gr_ent, gr_mem);
        }
    }
    if (!gr_file)
        return NULL;
    while (fgets(gr_line, sizeof gr_line, gr_file))
        if (parse_gr(gr_line, &gr_ent, gr_mem))
            return &gr_ent;
    return NULL;
}

static int gr_lookup(const char *name, gid_t gid, struct group *gr, char *buf, size_t size,
                     struct group **res)
{
    FILE *f = fopen("/etc/group", "re");
    char line[1024];
    char *mem[MAXMEM + 1];
    struct group tmp;
    int found = 0, n, i;
    size_t used = 0;
    char **outmem;

    *res = NULL;
    if (f) {
        while (fgets(line, sizeof line, f)) {
            if (!parse_gr(line, &tmp, mem))
                continue;
            if (name ? !strcmp(tmp.gr_name, name) : tmp.gr_gid == gid) {
                found = 1;
                break;
            }
        }
        fclose(f);
    }
    if (!found) {
        builtin_group(&tmp, mem);
        if (name ? strcmp(name, "root") : gid != 0)
            return 0;
    }
    for (n = 0; tmp.gr_mem[n]; n++)
        ;
    /* member pointer array first (aligned), then the strings */
    used = (size_t) (n + 1) * sizeof(char *);
    if (used > size)
        return ERANGE;
    outmem = (char **) (void *) buf;
    {
        const char *src[2] = { tmp.gr_name, tmp.gr_passwd };
        char **dst[2] = { &gr->gr_name, &gr->gr_passwd };
        for (i = 0; i < 2; i++) {
            size_t l = strlen(src[i]) + 1;
            if (used + l > size)
                return ERANGE;
            memcpy(buf + used, src[i], l);
            *dst[i] = buf + used;
            used += l;
        }
    }
    for (i = 0; i < n; i++) {
        size_t l = strlen(tmp.gr_mem[i]) + 1;
        if (used + l > size)
            return ERANGE;
        memcpy(buf + used, tmp.gr_mem[i], l);
        outmem[i] = buf + used;
        used += l;
    }
    outmem[n] = NULL;
    gr->gr_mem = outmem;
    gr->gr_gid = tmp.gr_gid;
    *res = gr;
    return 0;
}

int getgrnam_r(const char *name, struct group *gr, char *buf, size_t size, struct group **res)
{
    return gr_lookup(name, 0, gr, buf, size, res);
}

int getgrgid_r(gid_t gid, struct group *gr, char *buf, size_t size, struct group **res)
{
    return gr_lookup(NULL, gid, gr, buf, size, res);
}

struct group *getgrnam(const char *name)
{
    static struct group gr;
    static char *buf[256];
    struct group *res;
    int e = getgrnam_r(name, &gr, (char *) buf, sizeof buf, &res);
    if (e)
        errno = e;
    return res;
}

struct group *getgrgid(gid_t gid)
{
    static struct group gr;
    static char *buf[256];
    struct group *res;
    int e = getgrgid_r(gid, &gr, (char *) buf, sizeof buf, &res);
    if (e)
        errno = e;
    return res;
}

int getgrouplist(const char *user, gid_t gid, gid_t *groups, int *ngroups)
{
    struct group *g;
    int n = 0, max = *ngroups, i;

    if (n < max)
        groups[n] = gid;
    n++;
    setgrent();
    while ((g = getgrent())) {
        if (g->gr_gid == gid)
            continue;
        for (i = 0; g->gr_mem[i]; i++)
            if (!strcmp(g->gr_mem[i], user)) {
                if (n < max)
                    groups[n] = g->gr_gid;
                n++;
                break;
            }
    }
    endgrent();
    *ngroups = n;
    return n > max ? -1 : n;
}

int initgroups(const char *user, gid_t gid)
{
    (void) user;
    (void) gid;
    return 0;
}
