/* glob/globfree */

#include <glob.h>
#include <fnmatch.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <pwd.h>
#include <unistd.h>
#include <sys/stat.h>

struct ctx {
    glob_t *g;
    int flags;
    int (*errfunc)(const char *, int);
    size_t found;
};

static int add(struct ctx *c, const char *path, int mark)
{
    glob_t *g = c->g;
    size_t len = strlen(path);
    char *s;

    if (g->__alloc <= g->gl_offs + g->gl_pathc + 1) {
        size_t n = g->__alloc ? g->__alloc * 2 : g->gl_offs + 16;
        char **v = realloc(g->gl_pathv, n * sizeof *v);
        if (!v)
            return GLOB_NOSPACE;
        if (!g->gl_pathv) {
            size_t i;
            for (i = 0; i < g->gl_offs; i++)
                v[i] = NULL;
        }
        g->gl_pathv = v;
        g->__alloc = n;
    }
    s = malloc(len + 2);
    if (!s)
        return GLOB_NOSPACE;
    memcpy(s, path, len + 1);
    if (mark && len && s[len - 1] != '/') {
        s[len] = '/';
        s[len + 1] = 0;
    }
    g->gl_pathv[g->gl_offs + g->gl_pathc++] = s;
    g->gl_pathv[g->gl_offs + g->gl_pathc] = NULL;
    c->found++;
    return 0;
}

static int has_magic(const char *s, size_t n, int noescape)
{
    size_t i;
    for (i = 0; i < n; i++) {
        if (s[i] == '*' || s[i] == '?' || s[i] == '[')
            return 1;
        if (s[i] == '\\' && !noescape)
            i++;
    }
    return 0;
}

static int is_dir(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

/* Expands `pat` (remaining components) below the directory `base` */
static int expand(struct ctx *c, char *base, size_t blen, const char *pat)
{
    const char *end;
    size_t clen;
    int r;

    while (*pat == '/') {
        if (blen + 2 > 4096)
            return 0;
        base[blen++] = '/';
        base[blen] = 0;
        pat++;
    }
    if (!*pat) {
        struct stat st;
        if (blen && (c->flags & GLOB_ONLYDIR) && !is_dir(base))
            return 0;
        if (!blen || lstat(base, &st) == 0)
            return add(c, base, (c->flags & GLOB_MARK) && is_dir(base));
        return 0;
    }
    end = strchr(pat, '/');
    clen = end ? (size_t) (end - pat) : strlen(pat);
    if (!has_magic(pat, clen, c->flags & GLOB_NOESCAPE)) {
        /* literal component: copy it without the escapes */
        size_t i, nb = blen;
        for (i = 0; i < clen; i++) {
            if (pat[i] == '\\' && !(c->flags & GLOB_NOESCAPE) && i + 1 < clen)
                i++;
            if (nb + 2 > 4096)
                return 0;
            base[nb++] = pat[i];
        }
        base[nb] = 0;
        if (end) {
            struct stat st;
            if (stat(base, &st) < 0)
                return 0;
        }
        r = expand(c, base, nb, pat + clen);
        base[blen] = 0;
        return r;
    }
    {
        char comp[256];
        DIR *d;
        struct dirent *de;
        int fl = FNM_PERIOD | ((c->flags & GLOB_NOESCAPE) ? FNM_NOESCAPE : 0);

        if (clen >= sizeof comp)
            return 0;
        memcpy(comp, pat, clen);
        comp[clen] = 0;
        if (c->flags & GLOB_PERIOD)
            fl &= ~FNM_PERIOD;
        d = opendir(blen ? base : ".");
        if (!d) {
            if ((c->errfunc && c->errfunc(blen ? base : ".", errno)) || (c->flags & GLOB_ERR))
                return GLOB_ABORTED;
            return 0;
        }
        while ((de = readdir(d))) {
            size_t nl = strlen(de->d_name);
            if (fnmatch(comp, de->d_name, fl))
                continue;
            if ((de->d_name[0] == '.' && (!de->d_name[1] || (de->d_name[1] == '.' && !de->d_name[2]))) &&
                comp[0] != '.')
                continue;
            if (blen + nl + 2 > 4096)
                continue;
            memcpy(base + blen, de->d_name, nl + 1);
            if (end && de->d_type != DT_DIR && de->d_type != DT_UNKNOWN && de->d_type != DT_LNK)
                continue;
            r = expand(c, base, blen + nl, pat + clen);
            if (r) {
                closedir(d);
                base[blen] = 0;
                return r;
            }
        }
        closedir(d);
        base[blen] = 0;
    }
    return 0;
}

static int cmp(const void *a, const void *b)
{
    return strcmp(*(char *const *) a, *(char *const *) b);
}

int glob(const char *restrict pattern, int flags, int (*errfunc)(const char *, int), glob_t *restrict g)
{
    struct ctx c;
    char base[4096];
    const char *pat = pattern;
    size_t blen = 0, start;
    int r;

    if (!(flags & GLOB_APPEND)) {
        g->gl_pathc = 0;
        g->gl_pathv = NULL;
        g->__alloc = 0;
        if (!(flags & GLOB_DOOFFS))
            g->gl_offs = 0;
    }
    g->__flags = flags;
    c.g = g;
    c.flags = flags;
    c.errfunc = errfunc;
    c.found = 0;
    start = g->gl_pathc;
    base[0] = 0;

    if ((flags & GLOB_TILDE) && pattern[0] == '~') {
        const char *slash = strchrnul(pattern + 1, '/');
        const char *home = NULL;
        if (slash == pattern + 1) {
            home = getenv("HOME");
            if (!home) {
                struct passwd *pw = getpwuid(getuid());
                home = pw ? pw->pw_dir : NULL;
            }
        } else {
            char user[64];
            size_t ul = (size_t) (slash - pattern - 1);
            if (ul < sizeof user) {
                struct passwd *pw;
                memcpy(user, pattern + 1, ul);
                user[ul] = 0;
                pw = getpwnam(user);
                home = pw ? pw->pw_dir : NULL;
            }
        }
        if (home && strlen(home) < sizeof base) {
            strcpy(base, home);
            blen = strlen(base);
            pat = slash;
        }
    }
    r = expand(&c, base, blen, pat);
    if (r)
        return r;
    if (!c.found) {
        if (flags & GLOB_NOCHECK) {
            if (add(&c, pattern, 0))
                return GLOB_NOSPACE;
        } else
            return GLOB_NOMATCH;
    }
    if (!(flags & GLOB_NOSORT) && g->gl_pathc - start > 1)
        qsort(g->gl_pathv + g->gl_offs + start, g->gl_pathc - start, sizeof(char *), cmp);
    return 0;
}

void globfree(glob_t *g)
{
    size_t i;

    if (g->gl_pathv) {
        for (i = 0; i < g->gl_pathc; i++)
            free(g->gl_pathv[g->gl_offs + i]);
        free(g->gl_pathv);
    }
    g->gl_pathc = 0;
    g->gl_pathv = NULL;
    g->__alloc = 0;
}
