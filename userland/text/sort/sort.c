/*
 * sort - sort, merge or check lines of text files (POSIX, plus -g -h -M
 * -s -z -C from GNU).
 *
 * The whole input is kept in memory and sorted with a stable merge sort.
 * Keys (-k) follow POSIX: -k F1[.C1][mods][,F2[.C2][mods]]; without -t a
 * field is its leading blanks plus the following non-blanks. A key without
 * ordering modifiers inherits the global ones. Lines comparing equal on
 * every key are compared byte by byte, unless -s or -u.
 */
#include <ctype.h>
#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct line {
    char *s;
    size_t len;
};

#define M_NUM     0x001
#define M_GEN     0x002
#define M_HUMAN   0x004
#define M_MONTH   0x008
#define M_FOLD    0x010
#define M_DICT    0x020
#define M_NOPRINT 0x040
#define M_REV     0x080
#define M_BSTART  0x100     /* b on the start position */
#define M_BEND    0x200     /* b on the end position */
#define M_ORDER   (M_NUM | M_GEN | M_HUMAN | M_MONTH | M_FOLD | M_DICT | M_NOPRINT | M_REV | M_BSTART | M_BEND)

struct key {
    long f1, c1, f2, c2;    /* fields from 1; c2 == 0: end of field; f2 == 0: end of line */
    int mods;
};

static struct key *keys;
static int nkeys;
static int gmods;
static int tab = -1;        /* -t character */
static int uflag, sflag, cflag, mflag, zflag;
static const char *outfile;

static void die(const char *fmt, const char *arg)
{
    fputs("sort: ", stderr);
    fprintf(stderr, fmt, arg);
    fputc('\n', stderr);
    exit(2);
}

static void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (p == NULL)
        die("%s", "out of memory");
    return p;
}

static int is_blank(int c)
{
    return c == ' ' || c == '\t';
}

/* ---- key extraction ---- */

/* Start of field f (1-based) in s, or len if there aren't so many */
static size_t field_start(const char *s, size_t len, long f)
{
    size_t i = 0;

    for (long n = 1; n < f; n++) {
        if (tab >= 0) {
            while (i < len && (unsigned char) s[i] != tab)
                i++;
            if (i >= len)
                return len;
            i++;
        } else {
            while (i < len && is_blank((unsigned char) s[i]))
                i++;
            while (i < len && !is_blank((unsigned char) s[i]))
                i++;
            if (i >= len)
                return len;
        }
    }
    return i;
}

/* End of the field starting at i */
static size_t field_end(const char *s, size_t len, size_t i)
{
    if (tab >= 0) {
        while (i < len && (unsigned char) s[i] != tab)
            i++;
    } else {
        while (i < len && is_blank((unsigned char) s[i]))
            i++;
        while (i < len && !is_blank((unsigned char) s[i]))
            i++;
    }
    return i;
}

static void key_span(const struct key *k, const char *s, size_t len, size_t *rs, size_t *re)
{
    size_t b, e;

    b = field_start(s, len, k->f1);
    if (k->mods & M_BSTART) {
        while (b < len && is_blank((unsigned char) s[b]))
            b++;
    }
    {
        size_t fe = field_end(s, len, field_start(s, len, k->f1));

        if (k->c1 > 1)
            b = b + (size_t) (k->c1 - 1) < fe ? b + (size_t) (k->c1 - 1) : fe;
    }
    if (k->f2 == 0) {
        e = len;
    } else {
        size_t fs = field_start(s, len, k->f2);

        if (k->c2 == 0) {
            e = field_end(s, len, fs);
        } else {
            size_t fe = field_end(s, len, fs);

            if (k->mods & M_BEND) {
                while (fs < len && is_blank((unsigned char) s[fs]))
                    fs++;
            }
            e = fs + (size_t) k->c2 < fe ? fs + (size_t) k->c2 : fe;
        }
    }
    if (e < b)
        e = b;
    *rs = b;
    *re = e;
}

/* ---- comparisons ---- */

/* Compares two decimal numbers [-]digits[.digits] without converting them */
static int numcmp(const char *a, const char *ae, const char *b, const char *be)
{
    int sa = 1, sb = 1, r;
    const char *ia, *ib, *ja, *jb;
    size_t la, lb;

    while (a < ae && is_blank((unsigned char) *a))
        a++;
    while (b < be && is_blank((unsigned char) *b))
        b++;
    if (a < ae && *a == '-') {
        sa = -1;
        a++;
    } else if (a < ae && *a == '+') {
        a++;
    }
    if (b < be && *b == '-') {
        sb = -1;
        b++;
    } else if (b < be && *b == '+') {
        b++;
    }
    while (a < ae && *a == '0')
        a++;
    while (b < be && *b == '0')
        b++;
    ia = a;
    while (a < ae && isdigit((unsigned char) *a))
        a++;
    ib = b;
    while (b < be && isdigit((unsigned char) *b))
        b++;
    la = (size_t) (a - ia);
    lb = (size_t) (b - ib);
    /* fractional parts */
    ja = a;
    jb = b;
    if (ja < ae && *ja == '.') {
        ja++;
        a = ja;
        while (a < ae && isdigit((unsigned char) *a))
            a++;
    }
    if (jb < be && *jb == '.') {
        jb++;
        b = jb;
        while (b < be && isdigit((unsigned char) *b))
            b++;
    }
    {
        /* is either value zero? (-0 == 0) */
        int za = la == 0, zb = lb == 0;

        if (za)
            for (const char *p = ja; p < a && p < ae; p++)
                if (*p != '0' && isdigit((unsigned char) *p))
                    za = 0;
        if (zb)
            for (const char *p = jb; p < b && p < be; p++)
                if (*p != '0' && isdigit((unsigned char) *p))
                    zb = 0;
        if (za)
            sa = 1;
        if (zb)
            sb = 1;
        if (za && zb)
            return 0;
        if (sa != sb)
            return sa < sb ? -1 : 1;
    }
    if (la != lb) {
        r = la < lb ? -1 : 1;
        return r * sa;
    }
    r = memcmp(ia, ib, la);
    if (r != 0)
        return (r < 0 ? -1 : 1) * sa;
    /* compare fractions digit by digit (missing digits are 0) */
    for (;;) {
        int da = (ja < ae && isdigit((unsigned char) *ja)) ? *ja : -1;
        int db = (jb < be && isdigit((unsigned char) *jb)) ? *jb : -1;

        if (da < 0 && db < 0)
            return 0;
        if (da < 0)
            da = '0';
        if (db < 0)
            db = '0';
        if (da != db)
            return (da < db ? -1 : 1) * sa;
        if (ja < ae && isdigit((unsigned char) *ja))
            ja++;
        if (jb < be && isdigit((unsigned char) *jb))
            jb++;
    }
}

static int gencmp(const char *a, const char *ae, const char *b, const char *be)
{
    char ba[64], bb[64];
    size_t la = (size_t) (ae - a) < 63 ? (size_t) (ae - a) : 63;
    size_t lb = (size_t) (be - b) < 63 ? (size_t) (be - b) : 63;
    char *enda, *endb;
    double x, y;
    int va, vb;

    memcpy(ba, a, la);
    ba[la] = '\0';
    memcpy(bb, b, lb);
    bb[lb] = '\0';
    x = strtod(ba, &enda);
    y = strtod(bb, &endb);
    va = enda != ba;
    vb = endb != bb;
    if (!va || !vb)
        return va - vb;     /* non-numbers first */
    if (x != x || y != y)
        return (y != y) - (x != x);
    return x < y ? -1 : x > y;
}

static int human_value(const char *a, const char *ae, const char **numend)
{
    static const char suf[] = "KMGTPEZY";
    const char *p = a;

    while (p < ae && is_blank((unsigned char) *p))
        p++;
    if (p < ae && (*p == '-' || *p == '+'))
        p++;
    while (p < ae && (isdigit((unsigned char) *p) || *p == '.'))
        p++;
    *numend = p;
    if (p < ae) {
        const char *s = strchr(suf, toupper((unsigned char) *p));

        if (s != NULL && *p)
            return (int) (s - suf) + 1;
    }
    return 0;
}

static int humancmp(const char *a, const char *ae, const char *b, const char *be)
{
    const char *na, *nb;
    int sa = human_value(a, ae, &na), sb = human_value(b, be, &nb);
    const char *pa = a, *pb = b;
    int nega, negb;

    while (pa < ae && is_blank((unsigned char) *pa))
        pa++;
    while (pb < be && is_blank((unsigned char) *pb))
        pb++;
    nega = pa < ae && *pa == '-';
    negb = pb < be && *pb == '-';
    if (nega != negb)
        return nega ? -1 : 1;
    if (sa != sb)
        return (sa < sb ? -1 : 1) * (nega ? -1 : 1);
    return numcmp(a, na, b, nb);
}

static int month(const char *a, const char *ae)
{
    static const char *const names[] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                         "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };

    while (a < ae && is_blank((unsigned char) *a))
        a++;
    if (ae - a < 3)
        return 0;
    for (int i = 0; i < 12; i++)
        if (toupper((unsigned char) a[0]) == names[i][0] && toupper((unsigned char) a[1]) == names[i][1] &&
            toupper((unsigned char) a[2]) == names[i][2])
            return i + 1;
    return 0;
}

static int skip_char(int c, int mods)
{
    if ((mods & M_DICT) && !(isalnum(c) || is_blank(c)))
        return 1;
    if ((mods & M_NOPRINT) && !isprint(c))
        return 1;
    return 0;
}

static int textcmp(const char *a, const char *ae, const char *b, const char *be, int mods)
{
    if (!(mods & (M_FOLD | M_DICT | M_NOPRINT))) {
        size_t la = (size_t) (ae - a), lb = (size_t) (be - b);
        int r = memcmp(a, b, la < lb ? la : lb);

        if (r != 0)
            return r < 0 ? -1 : 1;
        return la < lb ? -1 : la > lb;
    }
    for (;;) {
        int ca, cb;

        while (a < ae && skip_char((unsigned char) *a, mods))
            a++;
        while (b < be && skip_char((unsigned char) *b, mods))
            b++;
        if (a >= ae || b >= be)
            return (a < ae) - (b < be);
        ca = (unsigned char) *a++;
        cb = (unsigned char) *b++;
        if (mods & M_FOLD) {
            ca = toupper(ca);
            cb = toupper(cb);
        }
        if (ca != cb)
            return ca < cb ? -1 : 1;
    }
}

static int keycmp(const struct key *k, const struct line *x, const struct line *y)
{
    size_t xs, xe, ys, ye;
    const char *a, *ae, *b, *be;
    int r, mods = k->mods;

    if (k->f1 == 0) {
        xs = ys = 0;
        xe = x->len;
        ye = y->len;
    } else {
        key_span(k, x->s, x->len, &xs, &xe);
        key_span(k, y->s, y->len, &ys, &ye);
    }
    a = x->s + xs;
    ae = x->s + xe;
    b = y->s + ys;
    be = y->s + ye;
    if (k->f1 == 0 && (mods & M_BSTART)) {
        while (a < ae && is_blank((unsigned char) *a))
            a++;
        while (b < be && is_blank((unsigned char) *b))
            b++;
    }
    if (mods & M_NUM)
        r = numcmp(a, ae, b, be);
    else if (mods & M_GEN)
        r = gencmp(a, ae, b, be);
    else if (mods & M_HUMAN)
        r = humancmp(a, ae, b, be);
    else if (mods & M_MONTH)
        r = month(a, ae) - month(b, be);
    else
        r = textcmp(a, ae, b, be, mods);
    if (r != 0)
        r = r < 0 ? -1 : 1;
    return (mods & M_REV) ? -r : r;
}

/* Compares on the keys only */
static int keys_cmp(const struct line *x, const struct line *y)
{
    for (int i = 0; i < nkeys; i++) {
        int r = keycmp(&keys[i], x, y);

        if (r != 0)
            return r;
    }
    return 0;
}

static int line_cmp(const struct line *x, const struct line *y)
{
    int r = keys_cmp(x, y);

    if (r != 0 || sflag || uflag)
        return r;
    r = textcmp(x->s, x->s + x->len, y->s, y->s + y->len, 0);
    return (gmods & M_REV) ? -r : r;
}

static void merge_sort(struct line *a, struct line *tmp, size_t n)
{
    size_t mid, i, j, k;

    if (n < 2)
        return;
    if (n < 8) {
        for (i = 1; i < n; i++) {
            struct line t = a[i];

            for (j = i; j > 0 && line_cmp(&a[j - 1], &t) > 0; j--)
                a[j] = a[j - 1];
            a[j] = t;
        }
        return;
    }
    mid = n / 2;
    merge_sort(a, tmp, mid);
    merge_sort(a + mid, tmp, n - mid);
    if (line_cmp(&a[mid - 1], &a[mid]) <= 0)
        return;
    memcpy(tmp, a, mid * sizeof(*a));
    i = 0;
    j = mid;
    k = 0;
    while (i < mid && j < n) {
        if (line_cmp(&a[j], &tmp[i]) < 0)
            a[k++] = a[j++];
        else
            a[k++] = tmp[i++];
    }
    while (i < mid)
        a[k++] = tmp[i++];
}

/* ---- input ---- */

static struct line *lines;
static size_t nlines, caplines;

static int read_file(const char *name)
{
    FILE *f = strcmp(name, "-") == 0 ? stdin : fopen(name, "r");
    char *buf = NULL;
    size_t cap = 0;
    ssize_t n;

    if (f == NULL) {
        fprintf(stderr, "sort: cannot read: %s: %s\n", name, strerror(errno));
        return -1;
    }
    while ((n = getdelim(&buf, &cap, zflag ? '\0' : '\n', f)) > 0) {
        if (buf[n - 1] == (zflag ? '\0' : '\n'))
            n--;
        if (nlines == caplines) {
            caplines = caplines ? caplines * 2 : 1024;
            lines = xrealloc(lines, caplines * sizeof(*lines));
        }
        lines[nlines].s = xrealloc(NULL, (size_t) n + 1);
        memcpy(lines[nlines].s, buf, (size_t) n);
        lines[nlines].s[n] = '\0';
        lines[nlines].len = (size_t) n;
        nlines++;
    }
    free(buf);
    if (ferror(f)) {
        fprintf(stderr, "sort: read failed: %s: %s\n", name, strerror(errno));
        return -1;
    }
    if (f != stdin)
        fclose(f);
    return 0;
}

/* ---- options ---- */

static int parse_mods(const char **pp, int *mods, int is_end)
{
    const char *p = *pp;

    for (;; p++) {
        switch (*p) {
        case 'b': *mods |= is_end ? M_BEND : M_BSTART; break;
        case 'd': *mods |= M_DICT; break;
        case 'f': *mods |= M_FOLD; break;
        case 'g': *mods |= M_GEN; break;
        case 'h': *mods |= M_HUMAN; break;
        case 'i': *mods |= M_NOPRINT; break;
        case 'M': *mods |= M_MONTH; break;
        case 'n': *mods |= M_NUM; break;
        case 'r': *mods |= M_REV; break;
        default:
            *pp = p;
            return 0;
        }
    }
}

static long parse_long(const char **pp)
{
    const char *p = *pp;
    long v = 0;

    if (!isdigit((unsigned char) *p))
        return -1;
    while (isdigit((unsigned char) *p))
        v = v * 10 + (*p++ - '0');
    *pp = p;
    return v;
}

static void add_key(const char *spec)
{
    struct key k = { 0, 1, 0, 0, 0 };
    const char *p = spec;

    k.f1 = parse_long(&p);
    if (k.f1 < 1)
        die("invalid number at field start: invalid count at start of '%s'", spec);
    if (*p == '.') {
        p++;
        k.c1 = parse_long(&p);
        if (k.c1 < 1)
            die("character offset is zero: invalid field specification '%s'", spec);
    }
    parse_mods(&p, &k.mods, 0);
    if (*p == ',') {
        p++;
        k.f2 = parse_long(&p);
        if (k.f2 < 1)
            die("invalid number after ',': invalid count at start of '%s'", spec);
        if (*p == '.') {
            p++;
            k.c2 = parse_long(&p);
            if (k.c2 < 0)
                die("invalid number after '.': invalid count at start of '%s'", spec);
        }
        parse_mods(&p, &k.mods, 1);
    }
    if (*p != '\0')
        die("invalid key specification '%s'", spec);
    keys = xrealloc(keys, (size_t) (nkeys + 1) * sizeof(*keys));
    keys[nkeys++] = k;
}

static void usage(void)
{
    fprintf(stderr, "usage: sort [-bcCdfghiMmnrsuz] [-k key]... [-o file] [-t char] [file...]\n");
    exit(2);
}

int main(int argc, char **argv)
{
    int c, err = 0;
    FILE *out;
    struct line *tmp;

    while ((c = getopt(argc, argv, "bcCdfghiMmnrsuzk:o:t:T:S:")) != -1) {
        switch (c) {
        case 'b': gmods |= M_BSTART | M_BEND; break;
        case 'd': gmods |= M_DICT; break;
        case 'f': gmods |= M_FOLD; break;
        case 'g': gmods |= M_GEN; break;
        case 'h': gmods |= M_HUMAN; break;
        case 'i': gmods |= M_NOPRINT; break;
        case 'M': gmods |= M_MONTH; break;
        case 'n': gmods |= M_NUM; break;
        case 'r': gmods |= M_REV; break;
        case 'c': cflag = 1; break;
        case 'C': cflag = 2; break;
        case 'm': mflag = 1; break;
        case 's': sflag = 1; break;
        case 'u': uflag = 1; break;
        case 'z': zflag = 1; break;
        case 'k': add_key(optarg); break;
        case 'o': outfile = optarg; break;
        case 'T': case 'S': break;     /* temporary directory, buffer size: unused */
        case 't':
            if (optarg[0] == '\\' && optarg[1] == '0' && optarg[2] == '\0')
                tab = '\0';
            else if (strlen(optarg) != 1)
                die("multi-character tab '%s'", optarg);
            else
                tab = (unsigned char) optarg[0];
            break;
        default:
            usage();
        }
    }
    /* keys without ordering modifiers inherit the global ones */
    for (int i = 0; i < nkeys; i++)
        if (!(keys[i].mods & M_ORDER))
            keys[i].mods = gmods;
    if (nkeys == 0) {
        keys = xrealloc(NULL, sizeof(*keys));
        keys[0] = (struct key){ 0, 1, 0, 0, gmods };
        nkeys = 1;
    }

    if (optind >= argc) {
        err |= read_file("-") != 0;
    } else {
        for (int i = optind; i < argc; i++)
            err |= read_file(argv[i]) != 0;
    }
    if (err)
        return 2;

    if (cflag) {
        for (size_t i = 1; i < nlines; i++) {
            int r = line_cmp(&lines[i - 1], &lines[i]);

            if (r > 0 || (uflag && r == 0)) {
                if (cflag == 1)
                    fprintf(stderr, "sort: %s:%zu: disorder: %s\n", optind < argc ? argv[optind] : "-",
                            i + 1, lines[i].s);
                return 1;
            }
        }
        return 0;
    }

    tmp = xrealloc(NULL, (nlines / 2 + 1) * sizeof(*tmp));
    merge_sort(lines, tmp, nlines);
    free(tmp);

    if (outfile != NULL) {
        out = fopen(outfile, "w");
        if (out == NULL)
            die("open failed: %s", outfile);
    } else {
        out = stdout;
    }
    for (size_t i = 0; i < nlines; i++) {
        if (uflag && i > 0 && keys_cmp(&lines[i - 1], &lines[i]) == 0)
            continue;
        fwrite(lines[i].s, 1, lines[i].len, out);
        putc(zflag ? '\0' : '\n', out);
    }
    if (fflush(out) != 0 || (out != stdout && fclose(out) != 0)) {
        fprintf(stderr, "sort: write failed: %s\n", strerror(errno));
        return 2;
    }
    (void) mflag;
    return 0;
}
