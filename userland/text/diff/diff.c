/*
 * diff - compare files line by line (POSIX: normal, -c/-C, -u/-U, -e,
 * -b, -r; plus -i -w -q -s -N -a -L from GNU). Exit status: 0 no
 * differences, 1 differences, 2 trouble.
 *
 * Lines are reduced to integer ids (equal after the -i/-b/-w
 * normalization <=> same id) and compared with Myers' O(ND) algorithm in
 * its linear-space form: find the middle snake, recurse on both halves.
 */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

struct line {
    const char *s;
    size_t len;
    int nl;             /* ends with a newline */
    unsigned hash;
    int id;
};

struct file {
    const char *name;   /* as shown */
    char *data;
    size_t size;
    struct line *lines;
    int n;
    struct stat st;
    int missing;        /* -N: absent file read as empty */
};

static int fmt = 'n';           /* n normal, u unified, c context, e ed */
static long context = 3;
static int iflag, bflag, wflag, qflag, sflag, rflag, Nflag, aflag;
static const char *labels[2];
static int nlabels;
static char **g_argv;
static int g_optind;

static void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);

    if (p == NULL) {
        fprintf(stderr, "diff: out of memory\n");
        exit(2);
    }
    return p;
}

static void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (p == NULL) {
        fprintf(stderr, "diff: out of memory\n");
        exit(2);
    }
    return p;
}

/* ---- reading and line ids ---- */

static int read_file(struct file *f, const char *path)
{
    FILE *fp;
    size_t cap = 0;

    f->data = NULL;
    f->size = 0;
    f->missing = 0;
    f->lines = NULL;
    f->n = 0;
    if (strcmp(path, "-") == 0) {
        fp = stdin;
        memset(&f->st, 0, sizeof(f->st));
        f->st.st_mtime = time(NULL);
    } else {
        if (stat(path, &f->st) != 0) {
            if (Nflag && errno == ENOENT) {
                f->missing = 1;
                memset(&f->st, 0, sizeof(f->st));
                f->data = xmalloc(1);
                return 0;
            }
            fprintf(stderr, "diff: %s: %s\n", path, strerror(errno));
            return -1;
        }
        fp = fopen(path, "r");
        if (fp == NULL) {
            fprintf(stderr, "diff: %s: %s\n", path, strerror(errno));
            return -1;
        }
    }
    for (;;) {
        size_t n;

        if (f->size + 4096 > cap) {
            cap = cap ? cap * 2 : 8192;
            f->data = xrealloc(f->data, cap);
        }
        n = fread(f->data + f->size, 1, cap - f->size, fp);
        if (n == 0)
            break;
        f->size += n;
    }
    if (f->data == NULL)
        f->data = xmalloc(1);
    if (ferror(fp)) {
        fprintf(stderr, "diff: %s: read error\n", path);
        if (fp != stdin)
            fclose(fp);
        return -1;
    }
    if (fp != stdin)
        fclose(fp);
    return 0;
}

static void split_lines(struct file *f)
{
    int cap = 64;

    f->n = 0;
    f->lines = xmalloc((size_t) cap * sizeof(*f->lines));
    for (size_t i = 0; i < f->size;) {
        const char *s = f->data + i;
        const char *nl = memchr(s, '\n', f->size - i);
        size_t len = nl ? (size_t) (nl - s) : f->size - i;

        if (f->n == cap) {
            cap *= 2;
            f->lines = xrealloc(f->lines, (size_t) cap * sizeof(*f->lines));
        }
        f->lines[f->n].s = s;
        f->lines[f->n].len = len;
        f->lines[f->n].nl = nl != NULL;
        f->n++;
        i += len + (nl != NULL);
    }
}

/* Next character of a line after normalization, -1 at the end */
struct cursor {
    const char *s, *e;
};

static int norm_next(struct cursor *c)
{
    for (;;) {
        int ch;

        if (c->s >= c->e)
            return -1;
        ch = (unsigned char) *c->s++;
        if ((wflag || bflag) && isspace(ch)) {
            if (wflag)
                continue;
            /* -b: a run of blanks counts as one space; trailing ones vanish */
            while (c->s < c->e && isspace((unsigned char) *c->s))
                c->s++;
            if (c->s >= c->e)
                return -1;
            return ' ';
        }
        return iflag ? tolower(ch) : ch;
    }
}

static unsigned line_hash(const struct line *l)
{
    struct cursor c = { l->s, l->s + l->len };
    unsigned h = 2166136261u;
    int ch;

    while ((ch = norm_next(&c)) >= 0)
        h = (h ^ (unsigned) ch) * 16777619u;
    return h ^ (unsigned) l->nl;
}

static int line_eq(const struct line *a, const struct line *b)
{
    struct cursor ca = { a->s, a->s + a->len }, cb = { b->s, b->s + b->len };

    if (a->nl != b->nl || a->hash != b->hash)
        return 0;
    if (!iflag && !bflag && !wflag)
        return a->len == b->len && memcmp(a->s, b->s, a->len) == 0;
    for (;;) {
        int x = norm_next(&ca), y = norm_next(&cb);

        if (x != y)
            return 0;
        if (x < 0)
            return 1;
    }
}

/* Gives equal lines the same id (hash table over both files) */
static void assign_ids(struct file *f1, struct file *f2)
{
    int total = f1->n + f2->n, size = 16, nids = 0;
    struct line **table;

    while (size < total * 2)
        size *= 2;
    table = calloc((size_t) size, sizeof(*table));
    if (table == NULL) {
        fprintf(stderr, "diff: out of memory\n");
        exit(2);
    }
    for (int k = 0; k < 2; k++) {
        struct file *f = k ? f2 : f1;

        for (int i = 0; i < f->n; i++) {
            struct line *l = &f->lines[i];
            unsigned slot;

            l->hash = line_hash(l);
            slot = l->hash & (unsigned) (size - 1);
            while (table[slot] != NULL && !line_eq(table[slot], l))
                slot = (slot + 1) & (unsigned) (size - 1);
            if (table[slot] == NULL) {
                table[slot] = l;
                l->id = nids++;
            } else {
                l->id = table[slot]->id;
            }
        }
    }
    free(table);
}

/* ---- Myers ---- */

static int *A, *B;
static char *chA, *chB;
static int *Vf, *Vr;    /* furthest x (forward) / u (reverse) per diagonal */

/*
 * Finds the middle snake of A[xo..xo+N) / B[yo..yo+M): the forward search
 * runs on (x, y), the reverse one on (u, v) = (N - x, M - y); diagonals
 * k = x - y and k' = u - v meet when delta - k == k' (delta = N - M).
 * Out-of-grid points are marked unreachable (-1).
 */
static void middle_snake(int xo, int N, int yo, int M, int *sx, int *sy, int *ex, int *ey)
{
    int delta = N - M, odd = delta & 1;

    for (int D = 0;; D++) {
        for (int k = -D; k <= D; k += 2) {
            int x, y, x0;
            int down = (k + 1 <= D - 1) ? Vf[k + 1] : -1;
            int right = (k - 1 >= -(D - 1) && Vf[k - 1] >= 0) ? Vf[k - 1] + 1 : -1;

            x = D == 0 ? 0 : (down > right ? down : right);
            y = x - k;
            if (x < 0 || x > N || y < 0 || y > M) {
                Vf[k] = -1;
                continue;
            }
            x0 = x;
            while (x < N && y < M && A[xo + x] == B[yo + y]) {
                x++;
                y++;
            }
            Vf[k] = x;
            if (odd && delta - k >= -(D - 1) && delta - k <= D - 1 && Vr[delta - k] >= 0 &&
                x + Vr[delta - k] >= N) {
                *sx = x0;
                *sy = x0 - k;
                *ex = x;
                *ey = y;
                return;
            }
        }
        for (int k = -D; k <= D; k += 2) {
            int u, v, u0;
            int down = (k + 1 <= D - 1) ? Vr[k + 1] : -1;
            int right = (k - 1 >= -(D - 1) && Vr[k - 1] >= 0) ? Vr[k - 1] + 1 : -1;

            u = D == 0 ? 0 : (down > right ? down : right);
            v = u - k;
            if (u < 0 || u > N || v < 0 || v > M) {
                Vr[k] = -1;
                continue;
            }
            u0 = u;
            while (u < N && v < M && A[xo + N - 1 - u] == B[yo + M - 1 - v]) {
                u++;
                v++;
            }
            Vr[k] = u;
            if (!odd && delta - k >= -D && delta - k <= D && Vf[delta - k] >= 0 && Vf[delta - k] + u >= N) {
                *sx = N - u;
                *sy = M - v;
                *ex = N - u0;
                *ey = M - (u0 - k);
                return;
            }
        }
    }
}

static void compareseq(int xoff, int xlim, int yoff, int ylim)
{
    int sx, sy, ex, ey;

    while (xoff < xlim && yoff < ylim && A[xoff] == B[yoff]) {
        xoff++;
        yoff++;
    }
    while (xlim > xoff && ylim > yoff && A[xlim - 1] == B[ylim - 1]) {
        xlim--;
        ylim--;
    }
    if (xoff == xlim) {
        for (int j = yoff; j < ylim; j++)
            chB[j] = 1;
        return;
    }
    if (yoff == ylim) {
        for (int i = xoff; i < xlim; i++)
            chA[i] = 1;
        return;
    }
    middle_snake(xoff, xlim - xoff, yoff, ylim - yoff, &sx, &sy, &ex, &ey);
    compareseq(xoff, xoff + sx, yoff, yoff + sy);
    compareseq(xoff + ex, xlim, yoff + ey, ylim);
}

/* ---- output ---- */

struct change {
    int a, na;      /* deleted lines A[a..a+na) */
    int b, nb;      /* inserted lines B[b..b+nb) */
};

static struct change *changes;
static int nchanges;

static void build_changes(int n1, int n2)
{
    int i = 0, j = 0, cap = 16;

    nchanges = 0;
    changes = xmalloc((size_t) cap * sizeof(*changes));
    while (i < n1 || j < n2) {
        struct change c;

        if (i < n1 && j < n2 && !chA[i] && !chB[j]) {
            i++;
            j++;
            continue;
        }
        c.a = i;
        c.b = j;
        while (i < n1 && chA[i])
            i++;
        while (j < n2 && chB[j])
            j++;
        c.na = i - c.a;
        c.nb = j - c.b;
        if (c.na == 0 && c.nb == 0)
            break;      /* inconsistent flags (can't happen) */
        if (nchanges == cap) {
            cap *= 2;
            changes = xrealloc(changes, (size_t) cap * sizeof(*changes));
        }
        changes[nchanges++] = c;
    }
}

static void put_line(const char *prefix, const struct line *l)
{
    fputs(prefix, stdout);
    fwrite(l->s, 1, l->len, stdout);
    putchar('\n');
    if (!l->nl)
        puts("\\ No newline at end of file");
}

/* Normal and ed ranges: start is 0-based */
static void put_range(int start, int n)
{
    if (n <= 1)
        printf("%d", n == 0 ? start : start + 1);
    else
        printf("%d,%d", start + 1, start + n);
}

static void out_normal(struct file *f1, struct file *f2)
{
    for (int k = 0; k < nchanges; k++) {
        struct change *c = &changes[k];
        char op = c->na == 0 ? 'a' : c->nb == 0 ? 'd' : 'c';

        put_range(c->a, c->na);
        putchar(op);
        put_range(c->b, c->nb);
        putchar('\n');
        for (int i = 0; i < c->na; i++)
            put_line("< ", &f1->lines[c->a + i]);
        if (op == 'c')
            puts("---");
        for (int j = 0; j < c->nb; j++)
            put_line("> ", &f2->lines[c->b + j]);
    }
}

/* ed script: changes from the last one, so line numbers stay valid */
static void out_ed(struct file *f2)
{
    for (int k = nchanges - 1; k >= 0; k--) {
        struct change *c = &changes[k];
        char op = c->na == 0 ? 'a' : c->nb == 0 ? 'd' : 'c';

        put_range(c->a, c->na);
        printf("%c\n", op);
        if (op == 'd')
            continue;
        for (int j = 0; j < c->nb; j++) {
            const struct line *l = &f2->lines[c->b + j];

            if (l->len == 1 && l->s[0] == '.') {
                /* a lone "." would end the text: write "..", then fix it */
                puts("..");
                puts(".");
                puts("s/.//");
                puts("a");
                continue;
            }
            fwrite(l->s, 1, l->len, stdout);
            putchar('\n');
        }
        puts(".");
    }
}

static void put_header(const char *mark, struct file *f, int idx)
{
    char tbuf[64];
    struct tm *tm;
    time_t t = f->st.st_mtime;

    if (nlabels > idx) {
        printf("%s %s\n", mark, labels[idx]);
        return;
    }
    tm = gmtime(&t);
    if (tm == NULL || strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S.000000000 +0000", tm) == 0)
        strcpy(tbuf, "1970-01-01 00:00:00.000000000 +0000");
    printf("%s %s\t%s\n", mark, f->name, tbuf);
}

/* Last change of the hunk starting at first: changes closer than 2*context */
static int hunk_end(int first)
{
    int last = first;

    while (last + 1 < nchanges && changes[last + 1].a - (changes[last].a + changes[last].na) <= 2 * context)
        last++;
    return last;
}

/* Lines of the hunk [first, last] with context: A[*a0..*a1), B[*b0..*b1) */
static void hunk_span(struct file *f1, int first, int last, int *a0, int *a1, int *b0, int *b1)
{
    struct change *c0 = &changes[first], *cl = &changes[last];
    int pre = c0->a < context ? c0->a : (int) context;
    int end = cl->a + cl->na;
    int post = f1->n - end < context ? f1->n - end : (int) context;

    *a0 = c0->a - pre;
    *b0 = c0->b - pre;
    *a1 = end + post;
    *b1 = cl->b + cl->nb + post;
}

static void unified_range(int start, int n)
{
    if (n == 1)
        printf("%d", start + 1);
    else if (n == 0)
        printf("%d,0", start);
    else
        printf("%d,%d", start + 1, n);
}

static void out_unified(struct file *f1, struct file *f2)
{
    put_header("---", f1, 0);
    put_header("+++", f2, 1);
    for (int first = 0; first < nchanges;) {
        int last = hunk_end(first), a0, a1, b0, b1, i;

        hunk_span(f1, first, last, &a0, &a1, &b0, &b1);
        fputs("@@ -", stdout);
        unified_range(a0, a1 - a0);
        fputs(" +", stdout);
        unified_range(b0, b1 - b0);
        puts(" @@");
        i = a0;
        for (int k = first; k <= last; k++) {
            struct change *c = &changes[k];

            for (; i < c->a; i++)
                put_line(" ", &f1->lines[i]);
            for (int x = 0; x < c->na; x++)
                put_line("-", &f1->lines[c->a + x]);
            for (int y = 0; y < c->nb; y++)
                put_line("+", &f2->lines[c->b + y]);
            i = c->a + c->na;
        }
        for (; i < a1; i++)
            put_line(" ", &f1->lines[i]);
        first = last + 1;
    }
}

static void context_range(int start, int n)
{
    if (n == 0)
        printf("%d", start);
    else if (n == 1)
        printf("%d", start + 1);
    else
        printf("%d,%d", start + 1, start + n);
}

static void out_context(struct file *f1, struct file *f2)
{
    put_header("***", f1, 0);
    put_header("---", f2, 1);
    for (int first = 0; first < nchanges;) {
        int last = hunk_end(first), a0, a1, b0, b1, anydel = 0, anyins = 0;

        hunk_span(f1, first, last, &a0, &a1, &b0, &b1);
        for (int k = first; k <= last; k++) {
            anydel |= changes[k].na > 0;
            anyins |= changes[k].nb > 0;
        }
        puts("***************");
        fputs("*** ", stdout);
        context_range(a0, a1 - a0);
        puts(" ****");
        if (anydel) {
            int i = a0;

            for (int k = first; k <= last; k++) {
                struct change *c = &changes[k];

                for (; i < c->a; i++)
                    put_line("  ", &f1->lines[i]);
                for (int x = 0; x < c->na; x++)
                    put_line(c->nb ? "! " : "- ", &f1->lines[c->a + x]);
                i = c->a + c->na;
            }
            for (; i < a1; i++)
                put_line("  ", &f1->lines[i]);
        }
        fputs("--- ", stdout);
        context_range(b0, b1 - b0);
        puts(" ----");
        if (anyins) {
            int j = b0;

            for (int k = first; k <= last; k++) {
                struct change *c = &changes[k];

                for (; j < c->b; j++)
                    put_line("  ", &f2->lines[j]);
                for (int y = 0; y < c->nb; y++)
                    put_line(c->na ? "! " : "+ ", &f2->lines[c->b + y]);
                j = c->b + c->nb;
            }
            for (; j < b1; j++)
                put_line("  ", &f2->lines[j]);
        }
        first = last + 1;
    }
}

static int is_binary(const struct file *f)
{
    size_t n = f->size < 4096 ? f->size : 4096;

    return !aflag && n > 0 && memchr(f->data, '\0', n) != NULL;
}

static void free_file(struct file *f)
{
    free(f->lines);
    free(f->data);
}

/* Compares two files; returns 0, 1 or 2 */
static int diff_files(const char *p1, const char *p2, const char *show1, const char *show2, int dir_mode)
{
    struct file f1, f2;
    int n1, n2, *vf, *vr;

    f1.name = show1;
    f2.name = show2;
    if (read_file(&f1, p1) != 0)
        return 2;
    if (read_file(&f2, p2) != 0) {
        free_file(&f1);
        return 2;
    }
    if (f1.size == f2.size && memcmp(f1.data, f2.data, f1.size) == 0 && f1.missing == f2.missing) {
        if (sflag)
            printf("Files %s and %s are identical\n", show1, show2);
        free_file(&f1);
        free_file(&f2);
        return 0;
    }
    if (is_binary(&f1) || is_binary(&f2)) {
        printf(qflag ? "Files %s and %s differ\n" : "Binary files %s and %s differ\n", show1, show2);
        free_file(&f1);
        free_file(&f2);
        return 1;
    }
    split_lines(&f1);
    split_lines(&f2);
    n1 = f1.n;
    n2 = f2.n;
    assign_ids(&f1, &f2);
    A = xmalloc((size_t) (n1 + 1) * sizeof(int));
    B = xmalloc((size_t) (n2 + 1) * sizeof(int));
    chA = calloc((size_t) n1 + 1, 1);
    chB = calloc((size_t) n2 + 1, 1);
    vf = xmalloc((size_t) (2 * (n1 + n2) + 5) * sizeof(int));
    vr = xmalloc((size_t) (2 * (n1 + n2) + 5) * sizeof(int));
    if (chA == NULL || chB == NULL) {
        fprintf(stderr, "diff: out of memory\n");
        exit(2);
    }
    Vf = vf + n1 + n2 + 2;
    Vr = vr + n1 + n2 + 2;
    for (int i = 0; i < n1; i++)
        A[i] = f1.lines[i].id;
    for (int j = 0; j < n2; j++)
        B[j] = f2.lines[j].id;
    compareseq(0, n1, 0, n2);
    free(vf);
    free(vr);
    build_changes(n1, n2);
    if (nchanges > 0) {
        if (qflag) {
            printf("Files %s and %s differ\n", show1, show2);
        } else {
            if (dir_mode) {
                fputs("diff", stdout);
                for (int i = 1; i < g_optind; i++)
                    printf(" %s", g_argv[i]);
                printf(" %s %s\n", show1, show2);
            }
            switch (fmt) {
            case 'u': out_unified(&f1, &f2); break;
            case 'c': out_context(&f1, &f2); break;
            case 'e': out_ed(&f2); break;
            default: out_normal(&f1, &f2); break;
            }
        }
    } else if (sflag) {
        printf("Files %s and %s are identical\n", show1, show2);
    }
    free(A);
    free(B);
    free(chA);
    free(chB);
    free(changes);
    free_file(&f1);
    free_file(&f2);
    return nchanges > 0;
}

static char *join(const char *dir, const char *name)
{
    size_t l = strlen(dir), n = l + strlen(name) + 2;
    char *p = xmalloc(n);

    snprintf(p, n, "%s%s%s", dir, l && dir[l - 1] == '/' ? "" : "/", name);
    return p;
}

static int cmpstr(const void *a, const void *b)
{
    return strcmp(*(char *const *) a, *(char *const *) b);
}

static char **list_dir(const char *path, int *count)
{
    DIR *d = opendir(path);
    struct dirent *de;
    char **v = NULL;
    int n = 0, cap = 0;

    *count = -1;
    if (d == NULL) {
        fprintf(stderr, "diff: %s: %s\n", path, strerror(errno));
        return NULL;
    }
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 16;
            v = xrealloc(v, (size_t) cap * sizeof(*v));
        }
        v[n++] = strdup(de->d_name);
    }
    closedir(d);
    if (n > 0)
        qsort(v, (size_t) n, sizeof(*v), cmpstr);
    *count = n;
    return v;
}

static int diff_dirs(const char *d1, const char *d2)
{
    int n1, n2, i = 0, j = 0, status = 0;
    char **l1 = list_dir(d1, &n1), **l2 = list_dir(d2, &n2);

    if (n1 < 0 || n2 < 0)
        return 2;
    while (i < n1 || j < n2) {
        int c = i >= n1 ? 1 : j >= n2 ? -1 : strcmp(l1[i], l2[j]);
        const char *name = c <= 0 ? l1[i] : l2[j];
        char *p1 = join(d1, name), *p2 = join(d2, name);
        struct stat s1, s2;
        int e1 = stat(p1, &s1), e2 = stat(p2, &s2);

        if (c < 0) {
            i++;
        } else if (c > 0) {
            j++;
        } else {
            i++;
            j++;
        }
        if (c != 0 && (!Nflag || (c < 0 ? S_ISDIR(s1.st_mode) : S_ISDIR(s2.st_mode)))) {
            printf("Only in %s: %s\n", c < 0 ? d1 : d2, name);
            status |= 1;
        } else if (c == 0 && e1 == 0 && e2 == 0 && S_ISDIR(s1.st_mode) && S_ISDIR(s2.st_mode)) {
            if (rflag)
                status |= diff_dirs(p1, p2);
            else
                printf("Common subdirectories: %s and %s\n", p1, p2);
        } else if (c == 0 && e1 == 0 && e2 == 0 && S_ISDIR(s1.st_mode) != S_ISDIR(s2.st_mode)) {
            printf("File %s is a %s while file %s is a %s\n", p1,
                   S_ISDIR(s1.st_mode) ? "directory" : "regular file", p2,
                   S_ISDIR(s2.st_mode) ? "directory" : "regular file");
            status |= 1;
        } else {
            int r = diff_files(p1, p2, p1, p2, 1);

            status = (r == 2 || status == 2) ? 2 : (status | r);
        }
        free(p1);
        free(p2);
    }
    for (int k = 0; k < n1; k++)
        free(l1[k]);
    for (int k = 0; k < n2; k++)
        free(l2[k]);
    free(l1);
    free(l2);
    return status;
}

static void usage(void)
{
    fprintf(stderr, "usage: diff [-abiNqrsw] [-c | -e | -u | -C n | -U n] [-L label] file1 file2\n");
    exit(2);
}

static long number(const char *s)
{
    char *end;
    long v = strtol(s, &end, 10);

    if (*s == '\0' || *end != '\0' || v < 0) {
        fprintf(stderr, "diff: invalid context length '%s'\n", s);
        exit(2);
    }
    return v;
}

int main(int argc, char **argv)
{
    static const struct option longopts[] = {
        { "label", required_argument, NULL, 'L' },
        { "brief", no_argument, NULL, 'q' },
        { "recursive", no_argument, NULL, 'r' },
        { "new-file", no_argument, NULL, 'N' },
        { "text", no_argument, NULL, 'a' },
        { "ignore-case", no_argument, NULL, 'i' },
        { "report-identical-files", no_argument, NULL, 's' },
        { NULL, 0, NULL, 0 },
    };
    const char *a, *b;
    struct stat sa, sb;
    int c, da, db, r;

    while ((c = getopt_long(argc, argv, "abBC:ceiL:NqrsuU:w", longopts, NULL)) != -1) {
        switch (c) {
        case 'a': aflag = 1; break;
        case 'b': bflag = 1; break;
        case 'B': break;
        case 'c': fmt = 'c'; context = 3; break;
        case 'C': fmt = 'c'; context = number(optarg); break;
        case 'e': fmt = 'e'; break;
        case 'i': iflag = 1; break;
        case 'L':
            if (nlabels < 2)
                labels[nlabels++] = optarg;
            break;
        case 'N': Nflag = 1; break;
        case 'q': qflag = 1; break;
        case 'r': rflag = 1; break;
        case 's': sflag = 1; break;
        case 'u': fmt = 'u'; context = 3; break;
        case 'U': fmt = 'u'; context = number(optarg); break;
        case 'w': wflag = 1; break;
        default: usage();
        }
    }
    g_argv = argv;
    g_optind = optind;
    if (argc - optind != 2)
        usage();
    a = argv[optind];
    b = argv[optind + 1];
    da = strcmp(a, "-") != 0 && stat(a, &sa) == 0 && S_ISDIR(sa.st_mode);
    db = strcmp(b, "-") != 0 && stat(b, &sb) == 0 && S_ISDIR(sb.st_mode);
    if (da && db) {
        r = diff_dirs(a, b);
    } else if (da || db) {
        /* file vs directory: compare with the file of the same name */
        const char *file = da ? b : a, *base = strrchr(file, '/');
        char *p;

        base = base ? base + 1 : file;
        p = join(da ? a : b, base);
        r = da ? diff_files(p, b, p, b, 0) : diff_files(a, p, a, p, 0);
        free(p);
    } else {
        r = diff_files(a, b, a, b, 0);
    }
    if (fflush(stdout) != 0)
        return 2;
    return r;
}
