/* make: targets, inference rules (pattern and suffix rules), built-in rules */
#include "make.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define FILE_BUCKETS 512
#define CHAIN_MAX 4

static struct file *files[FILE_BUCKETS];
static int nfiles;

struct srule {
    char *from, *to;
    struct recipe *recipe;
    int in_use;
    struct srule *next;
};

static struct srule *srules;
struct prule *prules;
struct patvar *patvars;
struct words suffixes;
struct recipe *default_recipe;
int silent_all, ignore_all, posix_mode, oneshell, delete_on_error;

static unsigned fhash(const char *s)
{
    unsigned h = 5381;

    while (*s)
        h = h * 33 + (unsigned char) *s++;
    return h % FILE_BUCKETS;
}

struct file *file_lookup(const char *name)
{
    for (struct file *f = files[fhash(name)]; f != NULL; f = f->hnext)
        if (strcmp(f->name, name) == 0)
            return f;
    return NULL;
}

struct file *file_get(const char *name)
{
    struct file *f = file_lookup(name);
    size_t n;
    const char *open;

    if (f != NULL)
        return f;
    f = xmalloc(sizeof(*f));
    memset(f, 0, sizeof(*f));
    f->name = xstrdup(name);
    n = strlen(name);
    open = strchr(name, '(');
    if (open != NULL && open != name && n > 2 && name[n - 1] == ')' && open < name + n - 2) {
        f->arch = xstrndup(name, (size_t) (open - name));
        f->member = xstrndup(open + 1, (size_t) (name + n - 2 - open));
    }
    f->hnext = files[fhash(name)];
    files[fhash(name)] = f;
    nfiles++;
    return f;
}

struct file **file_all(int *n)
{
    struct file **all = xmalloc(sizeof(*all) * (size_t) (nfiles + 1));
    int k = 0;

    for (int i = 0; i < FILE_BUCKETS; i++)
        for (struct file *f = files[i]; f != NULL; f = f->hnext)
            all[k++] = f;
    *n = k;
    return all;
}

void file_add_dep(struct file *f, struct file *d, int order_only)
{
    struct dep **pp = order_only ? &f->oo : &f->deps;

    for (; *pp != NULL; pp = &(*pp)->next)
        if ((*pp)->file == d)
            return;
    *pp = xmalloc(sizeof(**pp));
    (*pp)->file = d;
    (*pp)->next = NULL;
    d->mentioned = 1;
}

/* Modification time of an archive member (ar format, GNU and BSD long names) */
static int ar_member_time(const char *arch, const char *member, time_t *mtime)
{
    FILE *fp = fopen(arch, "rb");
    char magic[8], hdr[60];
    char *strtab = NULL;
    const char *base = strrchr(member, '/');
    int found = 0;

    base = base ? base + 1 : member;
    if (fp == NULL)
        return 0;
    if (fread(magic, 1, 8, fp) != 8 || memcmp(magic, "!<arch>\n", 8) != 0) {
        fclose(fp);
        return 0;
    }
    while (!found && fread(hdr, 1, 60, fp) == 60) {
        char name[256], num[16];
        long size, skip;
        size_t k;

        memcpy(num, hdr + 48, 10);
        num[10] = '\0';
        size = strtol(num, NULL, 10);
        skip = size + (size & 1);
        memcpy(name, hdr, 16);
        name[16] = '\0';
        if (strncmp(name, "// ", 3) == 0 || strncmp(name, "//\0", 3) == 0 || strncmp(name, "//  ", 4) == 0) {
            free(strtab);
            strtab = xmalloc((size_t) size + 1);
            if (fread(strtab, 1, (size_t) size, fp) != (size_t) size)
                break;
            strtab[size] = '\0';
            if (size & 1)
                fgetc(fp);
            continue;
        }
        if (name[0] == '/' && name[1] >= '0' && name[1] <= '9' && strtab != NULL) {
            const char *s = strtab + strtol(name + 1, NULL, 10);

            for (k = 0; k < sizeof(name) - 1 && s[k] && s[k] != '/' && s[k] != '\n'; k++)
                name[k] = s[k];
            name[k] = '\0';
        } else if (strncmp(name, "#1/", 3) == 0) {
            long len = strtol(name + 3, NULL, 10);

            if (len <= 0 || len >= (long) sizeof(name) || fread(name, 1, (size_t) len, fp) != (size_t) len)
                break;
            name[len] = '\0';
            skip -= len;
        } else {
            for (k = 0; k < 16 && name[k] != '/' && name[k] != ' '; k++)
                ;
            name[k] = '\0';
        }
        if (strcmp(name, base) == 0) {
            memcpy(num, hdr + 16, 12);
            num[12] = '\0';
            *mtime = (time_t) strtol(num, NULL, 10);
            found = 1;
            break;
        }
        if (fseek(fp, skip, SEEK_CUR) != 0)
            break;
    }
    free(strtab);
    fclose(fp);
    return found;
}

time_t file_mtime(struct file *f)
{
    struct stat st;

    if (f->stat_done)
        return f->mtime;
    f->stat_done = 1;
    f->exists = 0;
    f->mtime = 0;
    if (f->member != NULL) {
        if (ar_member_time(f->arch, f->member, &f->mtime))
            f->exists = 1;
    } else if (stat(f->name, &st) == 0) {
        f->exists = 1;
        f->mtime = st.st_mtime;
    }
    if (f->exists && f->oldfile)
        f->mtime = 1;
    return f->mtime;
}

void file_invalidate(struct file *f)
{
    f->stat_done = 0;
    if (f->arch != NULL) {
        struct file *a = file_lookup(f->arch);

        if (a != NULL)
            a->stat_done = 0;
    }
}

int file_exists_or_target(const char *name)
{
    struct file *f = file_lookup(name);
    struct stat st;

    if (f != NULL) {
        if (f->is_target || f->mentioned)
            return 1;
        file_mtime(f);
        return f->exists;
    }
    return stat(name, &st) == 0;
}

struct recipe *recipe_new(const struct loc *l)
{
    struct recipe *r = xmalloc(sizeof(*r));

    memset(r, 0, sizeof(*r));
    if (l != NULL)
        r->loc = *l;
    return r;
}

void recipe_add(struct recipe *r, const char *line, int lineno)
{
    if (r->n == r->cap) {
        r->cap = r->cap ? r->cap * 2 : 4;
        r->lines = xrealloc(r->lines, sizeof(char *) * (size_t) r->cap);
        r->linenos = xrealloc(r->linenos, sizeof(int) * (size_t) r->cap);
    }
    r->lines[r->n] = xstrdup(line);
    r->linenos[r->n++] = lineno;
}

int is_suffix(const char *s)
{
    for (int i = 0; i < suffixes.n; i++)
        if (strcmp(suffixes.w[i], s) == 0)
            return 1;
    return 0;
}

int split_suffix_rule(const char *name, char **from, char **to)
{
    if (name[0] != '.' || strchr(name, '/') != NULL)
        return 0;
    if (is_suffix(name)) {
        *from = xstrdup(name);
        *to = xstrdup("");
        return 1;
    }
    for (int i = 0; i < suffixes.n; i++) {
        size_t n = strlen(suffixes.w[i]);

        if (strncmp(name, suffixes.w[i], n) == 0 && is_suffix(name + n)) {
            *from = xstrdup(suffixes.w[i]);
            *to = xstrdup(name + n);
            return 1;
        }
    }
    return 0;
}

void suffix_rule_set(const char *from, const char *to, struct recipe *r)
{
    struct srule *s;

    for (s = srules; s != NULL; s = s->next)
        if (strcmp(s->from, from) == 0 && strcmp(s->to, to) == 0) {
            s->recipe = r;
            return;
        }
    s = xmalloc(sizeof(*s));
    s->from = xstrdup(from);
    s->to = xstrdup(to);
    s->recipe = r;
    s->in_use = 0;
    s->next = srules;
    srules = s;
}

static struct srule *srule_find(const char *from, const char *to)
{
    for (struct srule *s = srules; s != NULL; s = s->next)
        if (strcmp(s->from, from) == 0 && strcmp(s->to, to) == 0)
            return s;
    return NULL;
}

struct recipe *suffix_rule_get(const char *from, const char *to)
{
    struct srule *s = srule_find(from, to);

    return s ? s->recipe : NULL;
}

void prule_add(const char *target, struct words *prereqs, struct words *oo, struct recipe *r)
{
    struct prule **pp, *p;

    /* Same target and prerequisites: replace (no recipe: cancel) */
    for (pp = &prules; *pp != NULL; pp = &(*pp)->next) {
        int same = strcmp((*pp)->target, target) == 0 && (*pp)->prereqs.n == prereqs->n;

        for (int i = 0; same && i < prereqs->n; i++)
            same = strcmp((*pp)->prereqs.w[i], prereqs->w[i]) == 0;
        if (same) {
            p = *pp;
            *pp = p->next;
            break;
        }
    }
    if (r == NULL || r->n == 0)
        return;
    p = xmalloc(sizeof(*p));
    memset(p, 0, sizeof(*p));
    p->target = xstrdup(target);
    for (int i = 0; i < prereqs->n; i++)
        words_add(&p->prereqs, prereqs->w[i]);
    for (int i = 0; oo != NULL && i < oo->n; i++)
        words_add(&p->oo, oo->w[i]);
    p->recipe = r;
    /* Keep definition order: append */
    for (pp = &prules; *pp != NULL; pp = &(*pp)->next)
        ;
    *pp = p;
}

/* Prepends the implicit prerequisite list to f's dependencies */
static void apply_implicit(struct file *f, struct words *pre, struct words *oo, struct recipe *r,
                           const char *stem, size_t stemlen)
{
    struct dep *old = f->deps, **tail = &f->deps;

    f->deps = NULL;
    for (int i = 0; i < pre->n; i++) {
        struct file *d = file_get(pre->w[i]);
        struct dep *x;
        int dup = 0;

        for (x = f->deps; x != NULL; x = x->next)
            dup |= x->file == d;
        if (dup)
            continue;
        *tail = xmalloc(sizeof(**tail));
        (*tail)->file = d;
        (*tail)->next = NULL;
        tail = &(*tail)->next;
        d->mentioned = 1;
    }
    /* Explicit prerequisites follow, without duplicates */
    while (old != NULL) {
        struct dep *next = old->next, *x;
        int dup = 0;

        for (x = f->deps; x != NULL; x = x->next)
            dup |= x->file == old->file;
        if (dup) {
            free(old);
        } else {
            old->next = NULL;
            *tail = old;
            tail = &old->next;
        }
        old = next;
    }
    for (int i = 0; oo != NULL && i < oo->n; i++)
        file_add_dep(f, file_get(oo->w[i]), 1);
    f->recipe = r;
    f->loc = r->loc;
    free(f->stem);
    f->stem = xstrndup(stem, stemlen);
}

/* A prerequisite "ought to exist": it exists, is a target, or can be made */
static int can_make(const char *name, int depth)
{
    struct file *f;

    if (file_exists_or_target(name))
        return 1;
    if (depth >= CHAIN_MAX)
        return 0;
    f = file_get(name);
    if (f->implicit_tried)
        return f->recipe != NULL;
    if (find_implicit(f, depth + 1)) {
        f->intermediate = 1;
        return 1;
    }
    return 0;
}

static int try_prule(struct file *f, struct prule *r, int depth)
{
    const char *name = f->name, *file = name, *slash = strrchr(name, '/');
    const char *stem;
    size_t stemlen, dirlen = 0;
    struct words pre = {0};
    struct buf full;
    int ok = 1;

    if (strchr(r->target, '/') == NULL && slash != NULL) {
        file = slash + 1;
        dirlen = (size_t) (file - name);
    }
    if (!pattern_match(r->target, file, strlen(file), &stem, &stemlen))
        return 0;
    /* A match-anything rule never applies to a target that exists only as an intermediate */
    for (int i = 0; ok && i < r->prereqs.n; i++) {
        const char *p = r->prereqs.w[i];
        const char *pct = strchr(p, '%');
        struct buf b;

        buf_init(&b);
        if (pct == NULL) {
            buf_adds(&b, p);
        } else {
            buf_addn(&b, name, dirlen);
            buf_addn(&b, p, (size_t) (pct - p));
            buf_addn(&b, stem, stemlen);
            buf_adds(&b, pct + 1);
        }
        if (strcmp(b.s, name) == 0)
            ok = 0;
        else {
            r->in_use = 1;
            ok = can_make(b.s, depth);
            r->in_use = 0;
        }
        words_add(&pre, b.s);
        buf_free(&b);
    }
    if (ok) {
        struct words oo = {0};

        for (int i = 0; i < r->oo.n; i++) {
            char *w = NULL;
            const char *pct = strchr(r->oo.w[i], '%');
            struct buf b;

            buf_init(&b);
            if (pct == NULL)
                buf_adds(&b, r->oo.w[i]);
            else {
                buf_addn(&b, name, dirlen);
                buf_addn(&b, r->oo.w[i], (size_t) (pct - r->oo.w[i]));
                buf_addn(&b, stem, stemlen);
                buf_adds(&b, pct + 1);
            }
            w = buf_take(&b);
            words_add(&oo, w);
            free(w);
        }
        buf_init(&full);
        buf_addn(&full, name, dirlen);
        buf_addn(&full, stem, stemlen);
        apply_implicit(f, &pre, &oo, r->recipe, full.s, full.len);
        buf_free(&full);
        words_free(&oo);
    }
    words_free(&pre);
    return ok;
}

static int try_srule(struct file *f, struct srule *s, const char *base, size_t baselen, int depth)
{
    struct words pre = {0};
    struct buf src;
    int ok;

    if (s->in_use || s->recipe == NULL)
        return 0;
    buf_init(&src);
    buf_addn(&src, base, baselen);
    buf_adds(&src, s->from);
    s->in_use = 1;
    ok = strcmp(src.s, f->name) != 0 && can_make(src.s, depth);
    s->in_use = 0;
    if (ok) {
        words_add(&pre, src.s);
        apply_implicit(f, &pre, NULL, s->recipe, base, baselen);
        words_free(&pre);
    }
    buf_free(&src);
    return ok;
}

static int find_member_rule(struct file *f, int depth)
{
    static struct recipe *ar_recipe;
    const char *dot = strrchr(f->member, '.');

    /* POSIX: .c.a style rules on the member's base name */
    if (dot != NULL) {
        size_t baselen = (size_t) (dot - f->member);

        for (int i = 0; i < suffixes.n; i++) {
            struct srule *s = srule_find(suffixes.w[i], ".a");

            if (s != NULL && try_srule(f, s, f->member, baselen, depth)) {
                free(f->stem);
                f->stem = xstrndup(f->member, baselen);
                return 1;
            }
        }
    }
    /* GNU: (%): %  -> add the member file to the archive */
    if (can_make(f->member, depth)) {
        struct words pre = {0};

        if (ar_recipe == NULL) {
            ar_recipe = recipe_new(NULL);
            recipe_add(ar_recipe, "$(AR) $(ARFLAGS) $@ $<", 0);
        }
        words_add(&pre, f->member);
        apply_implicit(f, &pre, NULL, ar_recipe, f->member,
                       dot ? (size_t) (dot - f->member) : strlen(f->member));
        words_free(&pre);
        return 1;
    }
    return 0;
}

int find_implicit(struct file *f, int depth)
{
    size_t n = strlen(f->name);

    if (f->implicit_tried)
        return f->recipe != NULL;
    f->implicit_tried = 1;
    if (f->member != NULL)
        return find_member_rule(f, depth);
    for (struct prule *r = prules; r != NULL; r = r->next)
        if (!r->in_use && try_prule(f, r, depth))
            return 1;
    /* Double suffix rules: target suffix, then sources in .SUFFIXES order */
    for (int i = 0; i < suffixes.n; i++) {
        size_t sl = strlen(suffixes.w[i]);

        if (n <= sl || strcmp(f->name + n - sl, suffixes.w[i]) != 0)
            continue;
        for (int j = 0; j < suffixes.n; j++) {
            struct srule *s = srule_find(suffixes.w[j], suffixes.w[i]);

            if (s != NULL && try_srule(f, s, f->name, n - sl, depth))
                return 1;
        }
    }
    /* Single suffix rules */
    for (int j = 0; j < suffixes.n; j++) {
        struct srule *s = srule_find(suffixes.w[j], "");

        if (s != NULL && try_srule(f, s, f->name, n, depth))
            return 1;
    }
    return 0;
}

static void builtin_srule(const char *name, const char *const *lines)
{
    struct recipe *r = recipe_new(NULL);
    char *from, *to;

    for (; *lines != NULL; lines++)
        recipe_add(r, *lines, 0);
    if (split_suffix_rule(name, &from, &to)) {
        suffix_rule_set(from, to, r);
        free(from);
        free(to);
    }
}

void builtin_vars(void)
{
    static const char *const defs[][2] = {
        {"SHELL", "/bin/sh"}, {"CC", "cc"}, {"CFLAGS", "-O"}, {"AR", "ar"}, {"ARFLAGS", "-rv"},
        {"AS", "as"}, {"LD", "ld"}, {"LEX", "lex"}, {"YACC", "yacc"}, {"RM", "rm -f"},
        {"FC", "fort77"}, {"FFLAGS", "-O 1"}, {"SCCSFLAGS", ""}, {"GET", "get"},
        {"CPP", "$(CC) -E"}, {"CXX", "c++"},
    };

    for (size_t i = 0; i < sizeof(defs) / sizeof(defs[0]); i++)
        var_set(defs[i][0], defs[i][1], O_DEFAULT, F_RECURSIVE);
}

void builtin_rules(void)
{
    static const char *const c_bin[] = {"$(CC) $(CFLAGS) $(CPPFLAGS) $(LDFLAGS) -o $@ $< $(LDLIBS)", NULL};
    static const char *const c_o[] = {"$(CC) $(CFLAGS) $(CPPFLAGS) -c -o $@ $<", NULL};
    static const char *const s_o[] = {"$(AS) $(ASFLAGS) -o $@ $<", NULL};
    static const char *const y_c[] = {"$(YACC) $(YFLAGS) $<", "mv y.tab.c $@", NULL};
    static const char *const l_c[] = {"$(LEX) $(LFLAGS) $<", "mv lex.yy.c $@", NULL};
    static const char *const y_o[] = {"$(YACC) $(YFLAGS) $<", "$(CC) $(CFLAGS) -c y.tab.c",
                                      "rm -f y.tab.c", "mv y.tab.o $@", NULL};
    static const char *const l_o[] = {"$(LEX) $(LFLAGS) $<", "$(CC) $(CFLAGS) -c lex.yy.c",
                                      "rm -f lex.yy.c", "mv lex.yy.o $@", NULL};
    static const char *const c_a[] = {"$(CC) -c $(CFLAGS) $(CPPFLAGS) $<", "$(AR) $(ARFLAGS) $@ $*.o",
                                      "rm -f $*.o", NULL};
    static const char *const sh[] = {"cp $< $@", "chmod a+x $@", NULL};
    static const char *const sufs[] = {".o", ".c", ".y", ".l", ".a", ".sh", ".s", ".S", ".h"};

    for (size_t i = 0; i < sizeof(sufs) / sizeof(sufs[0]); i++)
        words_add(&suffixes, sufs[i]);
    builtin_srule(".c", c_bin);
    builtin_srule(".c.o", c_o);
    builtin_srule(".s.o", s_o);
    builtin_srule(".S.o", c_o);
    builtin_srule(".y.c", y_c);
    builtin_srule(".l.c", l_c);
    builtin_srule(".y.o", y_o);
    builtin_srule(".l.o", l_o);
    builtin_srule(".c.a", c_a);
    builtin_srule(".sh", sh);
}

void clear_builtin_rules(void)
{
    words_free(&suffixes);
    srules = NULL;
}

static void print_recipe(struct recipe *r)
{
    for (int i = 0; r != NULL && i < r->n; i++)
        printf("\t%s\n", r->lines[i]);
}

void print_database(void)
{
    int n;
    struct file **all;

    var_print_all();
    printf("# Suffixes\n.SUFFIXES:");
    for (int i = 0; i < suffixes.n; i++)
        printf(" %s", suffixes.w[i]);
    printf("\n\n# Inference rules\n");
    for (struct srule *s = srules; s != NULL; s = s->next) {
        printf("%s%s:\n", s->from, s->to);
        print_recipe(s->recipe);
        printf("\n");
    }
    for (struct prule *p = prules; p != NULL; p = p->next) {
        printf("%s:", p->target);
        for (int i = 0; i < p->prereqs.n; i++)
            printf(" %s", p->prereqs.w[i]);
        printf("\n");
        print_recipe(p->recipe);
        printf("\n");
    }
    printf("# Files\n");
    all = file_all(&n);
    for (int i = 0; i < n; i++) {
        struct file *f = all[i];

        if (!f->is_target)
            continue;
        printf("%s:%s", f->name, f->double_colon ? ":" : "");
        for (struct dep *d = f->deps; d != NULL; d = d->next)
            printf(" %s", d->file->name);
        if (f->oo != NULL) {
            printf(" |");
            for (struct dep *d = f->oo; d != NULL; d = d->next)
                printf(" %s", d->file->name);
        }
        printf("\n");
        print_recipe(f->recipe);
        for (struct dcrule *dc = f->dc; dc != NULL; dc = dc->next)
            print_recipe(dc->recipe);
        printf("\n");
    }
    free(all);
    fflush(stdout);
}
