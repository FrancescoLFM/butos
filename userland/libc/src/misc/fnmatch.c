/* fnmatch: shell wildcard matching (POSIX + FNM_CASEFOLD/FNM_LEADING_DIR) */

#include <fnmatch.h>
#include <string.h>
#include <ctype.h>

static int fold(int c, int flags)
{
    return (flags & FNM_CASEFOLD) ? tolower(c) : c;
}

static int class_match(const char *name, size_t len, int c)
{
#define CLASS(n, f) if (len == sizeof(n) - 1 && !memcmp(name, n, len)) return f(c) != 0;
    CLASS("alnum", isalnum)
    CLASS("alpha", isalpha)
    CLASS("blank", isblank)
    CLASS("cntrl", iscntrl)
    CLASS("digit", isdigit)
    CLASS("graph", isgraph)
    CLASS("lower", islower)
    CLASS("print", isprint)
    CLASS("punct", ispunct)
    CLASS("space", isspace)
    CLASS("upper", isupper)
    CLASS("xdigit", isxdigit)
#undef CLASS
    return 0;
}

/*
 * Matches a bracket expression at p (after '['). Returns the length of the
 * expression including the closing ']' and sets *hit, or 0 if malformed.
 */
static size_t bracket(const char *p, int c, int flags, int *hit)
{
    const char *start = p;
    int neg = 0, ok = 0;

    if (*p == '!' || *p == '^') {
        neg = 1;
        p++;
    }
    if (*p == ']') {
        ok |= c == ']';
        p++;
    }
    while (*p && *p != ']') {
        int lo, hi;
        if (p[0] == '[' && p[1] == ':') {
            const char *e = strstr(p + 2, ":]");
            if (!e)
                return 0;
            ok |= class_match(p + 2, (size_t) (e - p - 2), c);
            if ((flags & FNM_CASEFOLD) && !ok)
                ok |= class_match(p + 2, (size_t) (e - p - 2), isupper(c) ? tolower(c) : toupper(c));
            p = e + 2;
            continue;
        }
        if (*p == '\\' && !(flags & FNM_NOESCAPE) && p[1])
            p++;
        lo = (unsigned char) *p++;
        hi = lo;
        if (p[0] == '-' && p[1] && p[1] != ']') {
            p++;
            if (*p == '\\' && !(flags & FNM_NOESCAPE) && p[1])
                p++;
            hi = (unsigned char) *p++;
        }
        if (c >= lo && c <= hi)
            ok = 1;
        else if (flags & FNM_CASEFOLD) {
            int alt = isupper(c) ? tolower(c) : toupper(c);
            if (alt >= lo && alt <= hi)
                ok = 1;
        }
    }
    if (*p != ']')
        return 0;
    *hit = ok != neg;
    return (size_t) (p + 1 - start);
}

static int match(const char *p, const char *s, int flags, const char *sbase)
{
    for (;;) {
        int c = (unsigned char) *s;

        switch (*p) {
        case 0:
            if (!c)
                return 0;
            if ((flags & FNM_LEADING_DIR) && c == '/')
                return 0;
            return FNM_NOMATCH;
        case '?':
            if (!c || ((flags & FNM_PATHNAME) && c == '/'))
                return FNM_NOMATCH;
            if ((flags & FNM_PERIOD) && c == '.' &&
                (s == sbase || ((flags & FNM_PATHNAME) && s[-1] == '/')))
                return FNM_NOMATCH;
            p++;
            s++;
            break;
        case '*': {
            while (*p == '*')
                p++;
            if ((flags & FNM_PERIOD) && c == '.' &&
                (s == sbase || ((flags & FNM_PATHNAME) && s[-1] == '/')))
                return FNM_NOMATCH;
            if (!*p) {
                if (flags & FNM_PATHNAME)
                    return (flags & FNM_LEADING_DIR) || !strchr(s, '/') ? 0 : FNM_NOMATCH;
                return 0;
            }
            for (;; s++) {
                if (!match(p, s, flags & ~FNM_PERIOD, sbase))
                    return 0;
                if (!*s || ((flags & FNM_PATHNAME) && *s == '/'))
                    return FNM_NOMATCH;
            }
        }
        case '[': {
            int hit;
            size_t len;
            if (!c || ((flags & FNM_PATHNAME) && c == '/'))
                return FNM_NOMATCH;
            if ((flags & FNM_PERIOD) && c == '.' &&
                (s == sbase || ((flags & FNM_PATHNAME) && s[-1] == '/')))
                return FNM_NOMATCH;
            len = bracket(p + 1, c, flags, &hit);
            if (!len) {
                /* malformed: '[' is literal */
                if (c != '[')
                    return FNM_NOMATCH;
                p++;
                s++;
                break;
            }
            if (!hit)
                return FNM_NOMATCH;
            p += len + 1;
            s++;
            break;
        }
        case '\\':
            if (!(flags & FNM_NOESCAPE) && p[1])
                p++;
            /* fall through */
        default:
            if (fold((unsigned char) *p, flags) != fold(c, flags))
                return FNM_NOMATCH;
            p++;
            s++;
            break;
        }
    }
}

int fnmatch(const char *pattern, const char *string, int flags)
{
    return match(pattern, string, flags, string);
}
