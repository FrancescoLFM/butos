/* <libintl.h>: translations from the .mo files written by msgfmt. Catalogs must be in UTF-8 */

#include <errno.h>
#include <fcntl.h>
#include <libintl.h>
#include <limits.h>
#include <locale.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../internal/libc.h"
#include "../internal/lock.h"

#define DEFAULT_DIR     "/usr/share/locale"
#define MO_MAGIC        0x950412DE
#define LANGS_MAX       256

struct catalog {
    struct catalog *next;
    char *path;
    const uint32_t *map;        /* NULL: there isn't one */
    size_t len;
    const char *plural;         /* expression, NULL: that of English */
    int nplurals;
};

struct domain {
    struct domain *next;
    char *dir;
    int generation;             /* of _nl_msg_cat_cntr, when these were looked up */
    struct catalog *found[4];   /* NULL at the end */
    char name[];
};

extern int _nl_msg_cat_cntr;
/* Some configure scripts look for it, to tell the libc of GNU */
int _nl_domain_bindings;

static struct catalog *catalogs;
static struct domain *domains;
static char *current;           /* textdomain, NULL: "messages" */
static volatile int lock;

/* ---- plural forms: a C expression of n ---- */

struct expr {
    const char *p;
    unsigned long n;
    int depth;
};

static unsigned long ternary(struct expr *);

static void blanks(struct expr *e)
{
    while (*e->p == ' ' || *e->p == '\t')
        e->p++;
}

static unsigned long primary(struct expr *e)
{
    unsigned long v = 0;

    blanks(e);
    if (++e->depth > 50) {
        e->p = "";
    } else if (*e->p == '!') {
        e->p++;
        v = !primary(e);
    } else if (*e->p == '(') {
        e->p++;
        v = ternary(e);
        blanks(e);
        if (*e->p == ')')
            e->p++;
    } else if (*e->p == 'n') {
        e->p++;
        v = e->n;
    } else {
        while (*e->p >= '0' && *e->p <= '9')
            v = v * 10 + (unsigned long) (*e->p++ - '0');
    }
    e->depth--;
    return v;
}

/* Operators from the lowest priority: || && ==!= <> +- * / % */
static unsigned long binary(struct expr *e, int level)
{
    static const char ops[6][5][3] = {
        { "||" }, { "&&" }, { "==", "!=" }, { "<=", ">=", "<", ">" }, { "+", "-" }, { "*", "/", "%" }
    };
    unsigned long a, b;

    if (level == 6)
        return primary(e);
    a = binary(e, level + 1);
    for (;;) {
        const char *op = NULL;

        blanks(e);
        for (int i = 0; i < 5 && ops[level][i][0] && !op; i++)
            if (!strncmp(e->p, ops[level][i], strlen(ops[level][i])))
                op = ops[level][i];
        if (!op)
            return a;
        e->p += strlen(op);
        b = binary(e, level + 1);
        switch (op[0] | op[1] << 8) {
        case '|' | '|' << 8: a = a || b; break;
        case '&' | '&' << 8: a = a && b; break;
        case '=' | '=' << 8: a = a == b; break;
        case '!' | '=' << 8: a = a != b; break;
        case '<' | '=' << 8: a = a <= b; break;
        case '>' | '=' << 8: a = a >= b; break;
        case '<': a = a < b; break;
        case '>': a = a > b; break;
        case '+': a += b; break;
        case '-': a -= b; break;
        case '*': a *= b; break;
        case '/': a = b ? a / b : 0; break;
        case '%': a = b ? a % b : 0; break;
        }
    }
}

static unsigned long ternary(struct expr *e)
{
    unsigned long c = binary(e, 0), a, b;

    blanks(e);
    if (*e->p != '?')
        return c;
    e->p++;
    a = ternary(e);
    blanks(e);
    if (*e->p == ':')
        e->p++;
    b = ternary(e);
    return c ? a : b;
}

/* ---- catalogs ---- */

/* String i of a table (1 originals, 2 translations), NULL if the file is damaged */
static const char *string(const struct catalog *c, int table, uint32_t i, uint32_t *len)
{
    uint32_t at = c->map[2 + table] + i * 8, off;

    if (at > c->len - 8 || at % 4)
        return NULL;
    *len = c->map[at / 4];
    off = c->map[at / 4 + 1];
    if (off >= c->len || *len >= c->len - off || ((const char *) c->map)[off + *len])
        return NULL;
    return (const char *) c->map + off;
}

static const char *lookup(const struct catalog *c, const char *msg, uint32_t *len)
{
    uint32_t low = 0, high = c->map[2];

    while (low < high) {
        uint32_t mid = low + (high - low) / 2, n;
        const char *s = string(c, 1, mid, &n);
        int r = s ? strcmp(msg, s) : 0;

        if (!s)
            return NULL;
        if (r == 0)
            return string(c, 2, mid, len);
        if (r < 0)
            high = mid;
        else
            low = mid + 1;
    }
    return NULL;
}

static void load(struct catalog *c)
{
    struct stat st;
    const char *head, *s;
    uint32_t len;
    void *map;
    int fd = open(c->path, O_RDONLY | O_CLOEXEC);

    if (fd < 0)
        return;
    if (fstat(fd, &st) == 0 && st.st_size >= 28 && st.st_size < INT_MAX) {
        map = mmap(NULL, (size_t) st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (map != MAP_FAILED) {
            c->map = map;
            c->len = (size_t) st.st_size;
        }
    }
    close(fd);
    if (!c->map)
        return;
    if (c->map[0] != MO_MAGIC || c->map[2] > c->len / 16)
        goto bad;
    head = lookup(c, "", &len);
    if (!head)
        return;
    s = strstr(head, "charset=");
    if (s && strncasecmp(s + 8, "UTF-8", 5) && strncasecmp(s + 8, "ASCII", 5) && strncasecmp(s + 8, "US-ASCII", 8) &&
        strncmp(s + 8, "CHARSET", 7))
        goto bad;
    s = strstr(head, "nplurals=");
    if (s) {
        c->nplurals = atoi(s + 9);
        s = strstr(s, "plural=");
        while (s && s > head && s[-1] == 'n')
            s = strstr(s + 1, "plural=");
        c->plural = s ? s + 7 : NULL;
    }
    return;

bad:
    munmap((void *) c->map, c->len);
    c->map = NULL;
}

/* The catalog with a path, read once: NULL if it isn't there */
static struct catalog *catalog(const char *path)
{
    struct catalog *c;

    for (c = catalogs; c; c = c->next)
        if (!strcmp(c->path, path))
            return c->map ? c : NULL;
    c = calloc(1, sizeof *c);
    if (!c || !(c->path = strdup(path))) {
        free(c);
        return NULL;
    }
    load(c);
    c->next = catalogs;
    catalogs = c;
    return c->map ? c : NULL;
}

/* it_IT.UTF-8@euro: it_IT, then it */
static void add_language(struct domain *d, int *n, const char *lang, size_t len, const char *cat)
{
    char path[PATH_MAX];

    len = strcspn(lang, ".@:") < len ? strcspn(lang, ".@:") : len;
    while (len > 0 && *n < 3) {
        struct catalog *c;

        if (snprintf(path, sizeof path, "%s/%.*s/%s/%s.mo", d->dir ? d->dir : DEFAULT_DIR, (int) len, lang, cat,
                     d->name) < (int) sizeof path && (c = catalog(path)))
            d->found[(*n)++] = c;
        if (!memchr(lang, '_', len))
            break;
        while (lang[--len] != '_')
            ;
    }
}

static void find_catalogs(struct domain *d)
{
    const char *locale = __locale_name(LC_MESSAGES), *langs = getenv("LANGUAGE");
    int n = 0;

    memset(d->found, 0, sizeof d->found);
    d->generation = _nl_msg_cat_cntr;
    if (!strcmp(locale, "C"))
        return;
    if (langs && !strchr(langs, '/'))
        while (*langs) {
            size_t len = strcspn(langs, ":");

            /* English is what programs are written in */
            if (len >= 2 && !strncmp(langs, "en", 2))
                return;
            add_language(d, &n, langs, len, "LC_MESSAGES");
            langs += len + (langs[len] == ':');
        }
    add_language(d, &n, locale, strlen(locale), "LC_MESSAGES");
}

static struct domain *domain(const char *name, int create)
{
    struct domain *d;

    if (!name)
        name = current ? current : "messages";
    for (d = domains; d; d = d->next)
        if (!strcmp(d->name, name))
            return d;
    if (!create || !*name || strchr(name, '/'))
        return NULL;
    d = calloc(1, sizeof *d + strlen(name) + 1);
    if (d) {
        strcpy(d->name, name);
        d->generation = -1;
        d->next = domains;
        domains = d;
    }
    return d;
}

static char *translate(const char *name, const char *msg, const char *plural, unsigned long n)
{
    const char *res = NULL;
    struct domain *d;
    int err = errno;

    if (!msg)
        return NULL;
    LOCK(&lock);
    d = domain(name, 1);
    if (d) {
        if (d->generation != _nl_msg_cat_cntr)
            find_catalogs(d);
        for (int i = 0; d->found[i] && !res; i++) {
            const struct catalog *c = d->found[i];
            uint32_t len;

            res = lookup(c, msg, &len);
            if (res && plural) {
                struct expr e = { c->plural, n, 0 };
                unsigned long form = c->plural ? ternary(&e) : n != 1;
                const char *end = res + len;

                if (form >= (unsigned long) c->nplurals)
                    form = 0;
                while (form-- > 0 && res + strlen(res) + 1 <= end)
                    res += strlen(res) + 1;
            }
            if (res && !*res && *msg)
                res = NULL;
        }
    }
    UNLOCK(&lock);
    errno = err;
    return (char *) (res ? res : plural && n != 1 ? plural : msg);
}

/* ---- interface ---- */

char *dcngettext(const char *name, const char *msg, const char *plural, unsigned long n, int cat)
{
    (void) cat;
    return translate(name, msg, plural, n);
}

char *dngettext(const char *name, const char *msg, const char *plural, unsigned long n)
{
    return translate(name, msg, plural, n);
}

char *ngettext(const char *msg, const char *plural, unsigned long n)
{
    return translate(NULL, msg, plural, n);
}

char *dcgettext(const char *name, const char *msg, int cat)
{
    (void) cat;
    return translate(name, msg, NULL, 1);
}

char *dgettext(const char *name, const char *msg)
{
    return translate(name, msg, NULL, 1);
}

char *gettext(const char *msg)
{
    return translate(NULL, msg, NULL, 1);
}

char *textdomain(const char *name)
{
    if (name) {
        char *copy = *name ? strdup(name) : NULL;

        if (*name && !copy)
            return NULL;
        LOCK(&lock);
        /* The old one stays: who has it may still be reading */
        current = copy;
        UNLOCK(&lock);
    }
    return current ? current : "messages";
}

char *bindtextdomain(const char *name, const char *dir)
{
    char *copy = NULL, *res = NULL;
    struct domain *d;

    if (!name || !*name || (dir && !(copy = strdup(dir))))
        return NULL;
    LOCK(&lock);
    d = domain(name, 1);
    if (d) {
        if (copy) {
            d->dir = copy;
            d->generation = -1;
        }
        res = d->dir ? d->dir : DEFAULT_DIR;
    }
    UNLOCK(&lock);
    return res;
}

/* Everything is in UTF-8 */
char *bind_textdomain_codeset(const char *name, const char *codeset)
{
    if (!name || !*name)
        return NULL;
    return codeset && strcasecmp(codeset, "UTF-8") && strcasecmp(codeset, "UTF8") ? NULL : "UTF-8";
}
