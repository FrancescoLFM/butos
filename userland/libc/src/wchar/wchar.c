/* Wide characters: UTF-8 multibyte conversions and wide string functions */

#include <wchar.h>
#include <wctype.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#include <stdio.h>
#include <stdarg.h>
#include <time.h>

/* ---- UTF-8 ---- */

size_t mbrtowc(wchar_t *restrict wc, const char *restrict src, size_t n, mbstate_t *restrict st)
{
    static mbstate_t internal;
    const unsigned char *s = (const unsigned char *) src;
    unsigned int c, need;
    size_t i = 0;

    if (!st)
        st = &internal;
    if (!s) {
        st->__count = 0;
        return 0;
    }
    if (!n)
        return (size_t) -2;
    need = st->__count;
    c = st->__wc;
    if (!need) {
        unsigned char b = s[i++];
        if (b < 0x80) {
            if (wc)
                *wc = b;
            return b ? 1 : 0;
        }
        if (b >= 0xc2 && b <= 0xdf) {
            need = 1;
            c = b & 0x1f;
        } else if (b >= 0xe0 && b <= 0xef) {
            need = 2;
            c = b & 0x0f;
        } else if (b >= 0xf0 && b <= 0xf4) {
            need = 3;
            c = b & 0x07;
        } else {
            errno = EILSEQ;
            return (size_t) -1;
        }
    }
    while (need && i < n) {
        unsigned char b = s[i++];
        if ((b & 0xc0) != 0x80) {
            st->__count = 0;
            errno = EILSEQ;
            return (size_t) -1;
        }
        c = (c << 6) | (b & 0x3f);
        need--;
    }
    if (need) {
        st->__count = need;
        st->__wc = c;
        return (size_t) -2;
    }
    st->__count = 0;
    if ((c >= 0xd800 && c <= 0xdfff) || c > 0x10ffff) {
        errno = EILSEQ;
        return (size_t) -1;
    }
    if (wc)
        *wc = (wchar_t) c;
    return c ? i : 0;
}

size_t wcrtomb(char *restrict s, wchar_t wc, mbstate_t *restrict st)
{
    unsigned int c = (unsigned int) wc;
    char tmp[4];

    (void) st;
    if (!s)
        s = tmp;
    if (c < 0x80) {
        s[0] = (char) c;
        return 1;
    }
    if (c < 0x800) {
        s[0] = (char) (0xc0 | (c >> 6));
        s[1] = (char) (0x80 | (c & 0x3f));
        return 2;
    }
    if (c < 0x10000) {
        if (c >= 0xd800 && c <= 0xdfff) {
            errno = EILSEQ;
            return (size_t) -1;
        }
        s[0] = (char) (0xe0 | (c >> 12));
        s[1] = (char) (0x80 | ((c >> 6) & 0x3f));
        s[2] = (char) (0x80 | (c & 0x3f));
        return 3;
    }
    if (c < 0x110000) {
        s[0] = (char) (0xf0 | (c >> 18));
        s[1] = (char) (0x80 | ((c >> 12) & 0x3f));
        s[2] = (char) (0x80 | ((c >> 6) & 0x3f));
        s[3] = (char) (0x80 | (c & 0x3f));
        return 4;
    }
    errno = EILSEQ;
    return (size_t) -1;
}

int mbsinit(const mbstate_t *st)
{
    return !st || !st->__count;
}

size_t mbrlen(const char *restrict s, size_t n, mbstate_t *restrict st)
{
    static mbstate_t internal;
    return mbrtowc(NULL, s, n, st ? st : &internal);
}

int mbtowc(wchar_t *restrict wc, const char *restrict s, size_t n)
{
    mbstate_t st = { 0, 0 };
    size_t r;

    if (!s)
        return 0;
    r = mbrtowc(wc, s, n, &st);
    if (r == (size_t) -1 || r == (size_t) -2) {
        errno = EILSEQ;
        return -1;
    }
    return (int) r;
}

int mblen(const char *s, size_t n)
{
    return mbtowc(NULL, s, n);
}

int wctomb(char *s, wchar_t wc)
{
    if (!s)
        return 0;
    return (int) wcrtomb(s, wc, NULL);
}

size_t mbsnrtowcs(wchar_t *restrict ws, const char **restrict src, size_t nms, size_t wn,
                  mbstate_t *restrict st)
{
    const char *s = *src;
    size_t count = 0;
    mbstate_t internal = { 0, 0 };

    if (!st)
        st = &internal;
    while (!ws || count < wn) {
        wchar_t wc;
        size_t r = mbrtowc(&wc, s, nms, st);
        if (r == (size_t) -1) {
            if (ws)
                *src = s;
            return (size_t) -1;
        }
        if (r == (size_t) -2) {
            if (ws)
                *src = s + nms;
            return count;
        }
        if (r == 0) {
            if (ws) {
                ws[count] = 0;
                *src = NULL;
            }
            return count;
        }
        if (ws)
            ws[count] = wc;
        s += r;
        nms -= r;
        count++;
    }
    *src = s;
    return count;
}

size_t mbsrtowcs(wchar_t *restrict ws, const char **restrict src, size_t wn, mbstate_t *restrict st)
{
    return mbsnrtowcs(ws, src, (size_t) -1, wn, st);
}

size_t wcsnrtombs(char *restrict s, const wchar_t **restrict src, size_t nwc, size_t n,
                  mbstate_t *restrict st)
{
    const wchar_t *w = *src;
    size_t count = 0;
    char tmp[4];

    (void) st;
    while (nwc--) {
        size_t r;
        if (!*w) {
            if (s) {
                if (count < n)
                    s[count] = 0;
                *src = NULL;
            }
            return count;
        }
        r = wcrtomb(tmp, *w, NULL);
        if (r == (size_t) -1) {
            if (s)
                *src = w;
            return (size_t) -1;
        }
        if (s) {
            if (count + r > n) {
                *src = w;
                return count;
            }
            memcpy(s + count, tmp, r);
        }
        count += r;
        w++;
    }
    if (s)
        *src = w;
    return count;
}

size_t wcsrtombs(char *restrict s, const wchar_t **restrict src, size_t n, mbstate_t *restrict st)
{
    return wcsnrtombs(s, src, (size_t) -1, n, st);
}

size_t mbstowcs(wchar_t *restrict ws, const char *restrict s, size_t n)
{
    const char *p = s;
    return mbsrtowcs(ws, &p, n, NULL);
}

size_t wcstombs(char *restrict s, const wchar_t *restrict ws, size_t n)
{
    const wchar_t *p = ws;
    return wcsrtombs(s, &p, n, NULL);
}

wint_t btowc(int c)
{
    return c >= 0 && c < 0x80 ? (wint_t) c : WEOF;
}

int wctob(wint_t c)
{
    return c < 0x80 ? (int) c : EOF;
}

/* Display width: 0 for combining marks, 2 for East Asian wide ranges */
int wcwidth(wchar_t wc)
{
    unsigned c = (unsigned) wc;

    if (!c)
        return 0;
    if (c < 0x20 || (c >= 0x7f && c < 0xa0))
        return -1;
    if ((c >= 0x300 && c <= 0x36f) || (c >= 0x200b && c <= 0x200f) || (c >= 0xfe00 && c <= 0xfe0f))
        return 0;
    if ((c >= 0x1100 && c <= 0x115f) || (c >= 0x2e80 && c <= 0xa4cf) || (c >= 0xac00 && c <= 0xd7a3) ||
        (c >= 0xf900 && c <= 0xfaff) || (c >= 0xfe30 && c <= 0xfe4f) || (c >= 0xff00 && c <= 0xff60) ||
        (c >= 0xffe0 && c <= 0xffe6) || (c >= 0x1f300 && c <= 0x1f64f) || (c >= 0x20000 && c <= 0x3fffd))
        return 2;
    return 1;
}

int wcswidth(const wchar_t *s, size_t n)
{
    int w = 0;
    for (; n-- && *s; s++) {
        int k = wcwidth(*s);
        if (k < 0)
            return -1;
        w += k;
    }
    return w;
}

/* ---- wide strings ---- */

size_t wcslen(const wchar_t *s)
{
    const wchar_t *p = s;
    while (*p)
        p++;
    return (size_t) (p - s);
}

size_t wcsnlen(const wchar_t *s, size_t n)
{
    size_t i = 0;
    while (i < n && s[i])
        i++;
    return i;
}

wchar_t *wcscpy(wchar_t *restrict d, const wchar_t *restrict s)
{
    wchar_t *r = d;
    while ((*d++ = *s++))
        ;
    return r;
}

wchar_t *wcsncpy(wchar_t *restrict d, const wchar_t *restrict s, size_t n)
{
    wchar_t *r = d;
    for (; n && *s; n--)
        *d++ = *s++;
    for (; n; n--)
        *d++ = 0;
    return r;
}

wchar_t *wcscat(wchar_t *restrict d, const wchar_t *restrict s)
{
    wcscpy(d + wcslen(d), s);
    return d;
}

wchar_t *wcsncat(wchar_t *restrict d, const wchar_t *restrict s, size_t n)
{
    wchar_t *r = d;
    d += wcslen(d);
    for (; n && *s; n--)
        *d++ = *s++;
    *d = 0;
    return r;
}

int wcscmp(const wchar_t *a, const wchar_t *b)
{
    for (; *a && *a == *b; a++, b++)
        ;
    return *a < *b ? -1 : *a > *b;
}

int wcsncmp(const wchar_t *a, const wchar_t *b, size_t n)
{
    for (; n && *a && *a == *b; n--, a++, b++)
        ;
    return n ? (*a < *b ? -1 : *a > *b) : 0;
}

int wcscoll(const wchar_t *a, const wchar_t *b)
{
    return wcscmp(a, b);
}

int wcscasecmp(const wchar_t *a, const wchar_t *b)
{
    for (; *a && towlower((wint_t) *a) == towlower((wint_t) *b); a++, b++)
        ;
    return (int) towlower((wint_t) *a) - (int) towlower((wint_t) *b);
}

wchar_t *wcschr(const wchar_t *s, wchar_t c)
{
    for (;; s++) {
        if (*s == c)
            return (wchar_t *) s;
        if (!*s)
            return NULL;
    }
}

wchar_t *wcsrchr(const wchar_t *s, wchar_t c)
{
    const wchar_t *r = NULL;
    for (;; s++) {
        if (*s == c)
            r = s;
        if (!*s)
            return (wchar_t *) r;
    }
}

wchar_t *wcsstr(const wchar_t *restrict h, const wchar_t *restrict n)
{
    size_t nl = wcslen(n);
    if (!nl)
        return (wchar_t *) h;
    for (; *h; h++)
        if (!wcsncmp(h, n, nl))
            return (wchar_t *) h;
    return NULL;
}

size_t wcsspn(const wchar_t *s, const wchar_t *acc)
{
    const wchar_t *p = s;
    while (*p && wcschr(acc, *p))
        p++;
    return (size_t) (p - s);
}

size_t wcscspn(const wchar_t *s, const wchar_t *rej)
{
    const wchar_t *p = s;
    while (*p && !wcschr(rej, *p))
        p++;
    return (size_t) (p - s);
}

wchar_t *wcspbrk(const wchar_t *s, const wchar_t *acc)
{
    s += wcscspn(s, acc);
    return *s ? (wchar_t *) s : NULL;
}

wchar_t *wcstok(wchar_t *restrict s, const wchar_t *restrict sep, wchar_t **restrict save)
{
    wchar_t *end;

    if (!s && !(s = *save))
        return NULL;
    s += wcsspn(s, sep);
    if (!*s) {
        *save = NULL;
        return NULL;
    }
    end = s + wcscspn(s, sep);
    if (*end)
        *end++ = 0;
    else
        end = NULL;
    *save = end;
    return s;
}

wchar_t *wcsdup(const wchar_t *s)
{
    size_t n = wcslen(s) + 1;
    wchar_t *d = malloc(n * sizeof *d);
    return d ? wmemcpy(d, s, n) : NULL;
}

wchar_t *wmemcpy(wchar_t *restrict d, const wchar_t *restrict s, size_t n)
{
    return memcpy(d, s, n * sizeof *d);
}

wchar_t *wmemmove(wchar_t *d, const wchar_t *s, size_t n)
{
    return memmove(d, s, n * sizeof *d);
}

wchar_t *wmemset(wchar_t *d, wchar_t c, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++)
        d[i] = c;
    return d;
}

wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n)
{
    for (; n; n--, s++)
        if (*s == c)
            return (wchar_t *) s;
    return NULL;
}

int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n)
{
    for (; n; n--, a++, b++)
        if (*a != *b)
            return *a < *b ? -1 : 1;
    return 0;
}

/* Wide number parsing: narrow the ASCII prefix and reuse strto* */
static size_t narrow(const wchar_t *s, char *buf, size_t size)
{
    size_t i;
    for (i = 0; i + 1 < size && s[i] > 0 && s[i] < 0x80; i++)
        buf[i] = (char) s[i];
    buf[i] = 0;
    return i;
}

long wcstol(const wchar_t *restrict s, wchar_t **restrict end, int base)
{
    char buf[128], *e;
    long r;
    narrow(s, buf, sizeof buf);
    r = strtol(buf, &e, base);
    if (end)
        *end = (wchar_t *) s + (e - buf);
    return r;
}

unsigned long wcstoul(const wchar_t *restrict s, wchar_t **restrict end, int base)
{
    char buf[128], *e;
    unsigned long r;
    narrow(s, buf, sizeof buf);
    r = strtoul(buf, &e, base);
    if (end)
        *end = (wchar_t *) s + (e - buf);
    return r;
}

double wcstod(const wchar_t *restrict s, wchar_t **restrict end)
{
    char buf[512], *e;
    double r;
    narrow(s, buf, sizeof buf);
    r = strtod(buf, &e);
    if (end)
        *end = (wchar_t *) s + (e - buf);
    return r;
}

/* ---- wide stdio (byte oriented underneath, UTF-8) ---- */

wint_t fgetwc(FILE *f)
{
    mbstate_t st = { 0, 0 };
    char c;
    wchar_t wc;
    wint_t res = WEOF;
    size_t r;
    int ch;

    flockfile(f);
    do {
        ch = fgetc(f);
        if (ch == EOF)
            break;
        c = (char) ch;
        r = mbrtowc(&wc, &c, 1, &st);
        if (r == (size_t) -1)
            errno = EILSEQ;
        else if (r != (size_t) -2)
            res = (wint_t) wc;
    } while (r == (size_t) -2);
    funlockfile(f);
    return res;
}

wint_t getwc(FILE *f)
{
    return fgetwc(f);
}

wint_t getwchar(void)
{
    return fgetwc(stdin);
}

wint_t fputwc(wchar_t wc, FILE *f)
{
    char buf[4];
    size_t n = wcrtomb(buf, wc, NULL);

    if (n == (size_t) -1 || fwrite(buf, 1, n, f) != n)
        return WEOF;
    return (wint_t) wc;
}

wint_t putwc(wchar_t wc, FILE *f)
{
    return fputwc(wc, f);
}

wint_t putwchar(wchar_t wc)
{
    return fputwc(wc, stdout);
}

int fputws(const wchar_t *restrict s, FILE *restrict f)
{
    for (; *s; s++)
        if (fputwc(*s, f) == WEOF)
            return -1;
    return 0;
}

wint_t ungetwc(wint_t wc, FILE *f)
{
    char buf[4];
    size_t n = wcrtomb(buf, (wchar_t) wc, NULL), i;

    if (wc == WEOF || n == (size_t) -1)
        return WEOF;
    for (i = n; i-- > 0; )
        if (ungetc((unsigned char) buf[i], f) == EOF)
            return WEOF;
    return wc;
}

int fwide(FILE *f, int mode)
{
    (void) f;
    return mode;
}

int swprintf(wchar_t *restrict ws, size_t n, const wchar_t *restrict fmt, ...)
{
    /* minimal: narrow the format, print, widen the result */
    char nfmt[512], out[1024];
    va_list ap;
    size_t i;
    int r;

    narrow(fmt, nfmt, sizeof nfmt);
    va_start(ap, fmt);
    r = vsnprintf(out, sizeof out, nfmt, ap);
    va_end(ap);
    if (r < 0 || !n)
        return -1;
    for (i = 0; i + 1 < n && out[i]; i++)
        ws[i] = (unsigned char) out[i];
    ws[i] = 0;
    return (size_t) r >= n ? -1 : r;
}

size_t wcsftime(wchar_t *restrict ws, size_t n, const wchar_t *restrict fmt, const struct tm *restrict tm)
{
    char nfmt[256], out[512];
    size_t r, i;

    narrow(fmt, nfmt, sizeof nfmt);
    r = strftime(out, sizeof out, nfmt, tm);
    if (!r || r >= n)
        return 0;
    for (i = 0; i <= r; i++)
        ws[i] = (unsigned char) out[i];
    return r;
}

/* ---- wctype: ASCII classes, everything above 0x7f printable/alphabetic ---- */

int iswalnum(wint_t c) { return c < 0x80 ? isalnum((int) c) : iswalpha(c); }
int iswalpha(wint_t c) { return c < 0x80 ? isalpha((int) c) : c >= 0xa0; }
int iswblank(wint_t c) { return c == ' ' || c == '\t'; }
int iswcntrl(wint_t c) { return c < 0x20 || (c >= 0x7f && c < 0xa0); }
int iswdigit(wint_t c) { return c >= '0' && c <= '9'; }
int iswgraph(wint_t c) { return c < 0x80 ? isgraph((int) c) : c >= 0xa1; }
int iswlower(wint_t c) { return c < 0x80 ? islower((int) c) : 0; }
int iswprint(wint_t c) { return c < 0x80 ? isprint((int) c) : c >= 0xa0; }
int iswpunct(wint_t c) { return c < 0x80 ? ispunct((int) c) : 0; }
int iswspace(wint_t c) { return c < 0x80 ? isspace((int) c) : c == 0x2028 || c == 0x2029 || c == 0x3000; }
int iswupper(wint_t c) { return c < 0x80 ? isupper((int) c) : 0; }
int iswxdigit(wint_t c) { return c < 0x80 && isxdigit((int) c); }
wint_t towlower(wint_t c) { return c < 0x80 ? (wint_t) tolower((int) c) : c; }
wint_t towupper(wint_t c) { return c < 0x80 ? (wint_t) toupper((int) c) : c; }

static const char *const class_names[] = {
    "alnum", "alpha", "blank", "cntrl", "digit", "graph",
    "lower", "print", "punct", "space", "upper", "xdigit", NULL
};

wctype_t wctype(const char *name)
{
    int i;
    for (i = 0; class_names[i]; i++)
        if (!strcmp(name, class_names[i]))
            return (wctype_t) (i + 1);
    return 0;
}

int iswctype(wint_t c, wctype_t t)
{
    switch (t) {
    case 1: return iswalnum(c);
    case 2: return iswalpha(c);
    case 3: return iswblank(c);
    case 4: return iswcntrl(c);
    case 5: return iswdigit(c);
    case 6: return iswgraph(c);
    case 7: return iswlower(c);
    case 8: return iswprint(c);
    case 9: return iswpunct(c);
    case 10: return iswspace(c);
    case 11: return iswupper(c);
    case 12: return iswxdigit(c);
    }
    return 0;
}

static const int trans_lower = 1, trans_upper = 2;

wctrans_t wctrans(const char *name)
{
    if (!strcmp(name, "tolower"))
        return &trans_lower;
    if (!strcmp(name, "toupper"))
        return &trans_upper;
    return NULL;
}

wint_t towctrans(wint_t c, wctrans_t t)
{
    if (t == &trans_lower)
        return towlower(c);
    if (t == &trans_upper)
        return towupper(c);
    return c;
}
