/* <iconv.h>: every character goes through its Unicode number */

#include <errno.h>
#include <iconv.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum kind { UTF8, ASCII, LATIN1, LATIN9, CP1252, UTF16, UCS2, UTF32 };

struct charset {
    enum kind kind;
    char big;           /* endian */
    char mark;          /* byte order mark at the beginning */
};

struct conversion {
    struct charset from, to;
    char start;         /* no input yet */
    char started;       /* the mark of the output was written */
    char translit, ignore;
};

static const struct {
    const char *name;
    struct charset set;
} names[] = {
    { "UTF8", { UTF8, 0, 0 } }, { "ASCII", { ASCII, 0, 0 } }, { "USASCII", { ASCII, 0, 0 } },
    { "ANSIX3.41968", { ASCII, 0, 0 } }, { "ISO646US", { ASCII, 0, 0 } }, { "646", { ASCII, 0, 0 } },
    { "C", { ASCII, 0, 0 } }, { "ISO88591", { LATIN1, 0, 0 } }, { "LATIN1", { LATIN1, 0, 0 } },
    { "L1", { LATIN1, 0, 0 } }, { "ISO885915", { LATIN9, 0, 0 } }, { "LATIN9", { LATIN9, 0, 0 } },
    { "CP1252", { CP1252, 0, 0 } }, { "WINDOWS1252", { CP1252, 0, 0 } }, { "UTF16", { UTF16, 0, 1 } },
    { "UTF16LE", { UTF16, 0, 0 } }, { "UTF16BE", { UTF16, 1, 0 } }, { "UCS2", { UCS2, 0, 0 } },
    { "ISO10646UCS2", { UCS2, 0, 0 } }, { "UCS2LE", { UCS2, 0, 0 } }, { "UNICODELITTLE", { UCS2, 0, 0 } },
    { "UCS2BE", { UCS2, 1, 0 } }, { "UNICODEBIG", { UCS2, 1, 0 } }, { "UTF32", { UTF32, 0, 1 } },
    { "UTF32LE", { UTF32, 0, 0 } }, { "UTF32BE", { UTF32, 1, 0 } }, { "UCS4", { UTF32, 1, 0 } },
    { "ISO10646UCS4", { UTF32, 1, 0 } }, { "UCS4LE", { UTF32, 0, 0 } }, { "UCS4BE", { UTF32, 1, 0 } },
    { "WCHART", { UTF32, 0, 0 } }, { "INTERNAL", { UTF32, 0, 0 } },
};

/* 0x80-0x9F */
static const uint16_t cp1252[32] = {
    0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178,
};
static const struct {
    unsigned char byte;
    uint16_t code;
} latin9[] = {
    { 0xA4, 0x20AC }, { 0xA6, 0x0160 }, { 0xA8, 0x0161 }, { 0xB4, 0x017D }, { 0xB8, 0x017E }, { 0xBC, 0x0152 },
    { 0xBD, 0x0153 }, { 0xBE, 0x0178 },
};

/* Without case, '-', '_' and ' ' */
static int parse(const char *name, struct charset *set, struct conversion *c)
{
    char buf[32];
    size_t n = 0;

    for (; *name && *name != '/'; name++)
        if (!strchr("-_ ", *name)) {
            if (n == sizeof buf - 1)
                return 0;
            buf[n++] = *name;
        }
    buf[n] = '\0';
    if (c) {
        c->translit = strcasestr(name, "//TRANSLIT") != NULL;
        c->ignore = strcasestr(name, "//IGNORE") != NULL;
    }
    /* "": that of the locale */
    if (n == 0)
        strcpy(buf, "UTF8");
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (!strcasecmp(buf, names[i].name)) {
            *set = names[i].set;
            return 1;
        }
    return 0;
}

iconv_t iconv_open(const char *to, const char *from)
{
    struct conversion *c = calloc(1, sizeof *c);

    if (!c)
        return (iconv_t) -1;
    if (!parse(to, &c->to, c) || !parse(from, &c->from, NULL)) {
        free(c);
        errno = EINVAL;
        return (iconv_t) -1;
    }
    c->start = 1;
    return c;
}

int iconv_close(iconv_t cd)
{
    free(cd);
    return 0;
}

static uint32_t get(const unsigned char *p, int n, int big)
{
    uint32_t v = 0;

    for (int i = 0; i < n; i++)
        v |= (uint32_t) p[i] << 8 * (big ? n - 1 - i : i);
    return v;
}

static void put(unsigned char *p, int n, int big, uint32_t v)
{
    for (int i = 0; i < n; i++)
        p[i] = (unsigned char) (v >> 8 * (big ? n - 1 - i : i));
}

#define INVALID     (-1)
#define INCOMPLETE  (-2)

/* Bytes of the next character, or one of those */
static int decode(const struct charset *set, const unsigned char *p, size_t len, uint32_t *code)
{
    static const uint32_t least[5] = { 0, 0, 0x80, 0x800, 0x10000 };
    int n;

    switch (set->kind) {
    case ASCII:
        *code = p[0];
        return p[0] < 0x80 ? 1 : INVALID;
    case LATIN9:
        for (size_t i = 0; i < sizeof latin9 / sizeof latin9[0]; i++)
            if (latin9[i].byte == p[0]) {
                *code = latin9[i].code;
                return 1;
            }
        *code = p[0];
        return 1;
    case CP1252:
        *code = p[0] >= 0x80 && p[0] < 0xA0 ? cp1252[p[0] - 0x80] : p[0];
        return *code || !p[0] ? 1 : INVALID;
    case LATIN1:
        *code = p[0];
        return 1;
    case UTF8:
        if (p[0] < 0x80) {
            *code = p[0];
            return 1;
        }
        n = p[0] >= 0xF0 ? 4 : p[0] >= 0xE0 ? 3 : 2;
        if (p[0] < 0xC2 || p[0] > 0xF4)
            return INVALID;
        *code = p[0] & (0x7F >> n);
        for (int i = 1; i < n; i++) {
            if ((size_t) i >= len)
                return INCOMPLETE;
            if ((p[i] & 0xC0) != 0x80)
                return INVALID;
            *code = *code << 6 | (p[i] & 0x3F);
        }
        return *code < least[n] || *code > 0x10FFFF || (*code >= 0xD800 && *code < 0xE000) ? INVALID : n;
    case UTF16:
    case UCS2:
        if (len < 2)
            return INCOMPLETE;
        *code = get(p, 2, set->big);
        if (*code < 0xD800 || *code >= 0xE000)
            return 2;
        if (set->kind == UCS2 || *code >= 0xDC00)
            return INVALID;
        if (len < 4)
            return INCOMPLETE;
        else {
            uint32_t low = get(p + 2, 2, set->big);

            if (low < 0xDC00 || low >= 0xE000)
                return INVALID;
            *code = 0x10000 + ((*code - 0xD800) << 10) + (low - 0xDC00);
            return 4;
        }
    default:
        if (len < 4)
            return INCOMPLETE;
        *code = get(p, 4, set->big);
        return *code > 0x10FFFF || (*code >= 0xD800 && *code < 0xE000) ? INVALID : 4;
    }
}

/* Bytes written in buf (4 at most), 0 if the character isn't in the set */
static int encode(const struct charset *set, uint32_t code, unsigned char *buf)
{
    switch (set->kind) {
    case ASCII:
        buf[0] = (unsigned char) code;
        return code < 0x80;
    case LATIN9:
        buf[0] = (unsigned char) code;
        for (size_t i = 0; i < sizeof latin9 / sizeof latin9[0]; i++) {
            if (latin9[i].code == code) {
                buf[0] = latin9[i].byte;
                return 1;
            }
            if (latin9[i].byte == code)
                return 0;
        }
        return code < 0x100;
    case CP1252:
        for (int i = 0; i < 32 && code >= 0x100; i++)
            if (cp1252[i] == code) {
                buf[0] = (unsigned char) (0x80 + i);
                return 1;
            }
        buf[0] = (unsigned char) code;
        return code < 0x80 || (code >= 0xA0 && code < 0x100);
    case LATIN1:
        buf[0] = (unsigned char) code;
        return code < 0x100;
    case UTF8: {
        int n = code < 0x80 ? 1 : code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;

        if (n == 1) {
            buf[0] = (unsigned char) code;
            return 1;
        }
        for (int i = n - 1; i > 0; i--, code >>= 6)
            buf[i] = (unsigned char) (0x80 | (code & 0x3F));
        buf[0] = (unsigned char) ((0xF00 >> n) | code);
        return n;
    }
    case UTF16:
    case UCS2:
        if (code < 0x10000) {
            put(buf, 2, set->big, code);
            return 2;
        }
        if (set->kind == UCS2)
            return 0;
        put(buf, 2, set->big, 0xD800 + ((code - 0x10000) >> 10));
        put(buf + 2, 2, set->big, 0xDC00 + (code & 0x3FF));
        return 4;
    default:
        put(buf, 4, set->big, code);
        return 4;
    }
}

/* Something similar in ASCII */
static uint32_t similar(uint32_t code)
{
    static const char latin[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";

    if (code >= 0xC0 && code < 0x100)
        return (uint32_t) latin[code - 0xC0];
    switch (code) {
    case 0xA0: case 0x2002: case 0x2003: case 0x2009: case 0x202F: return ' ';
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2212: return '-';
    case 0x2018: case 0x2019: case 0x201A: case 0x2032: case 0xB4: return '\'';
    case 0x201C: case 0x201D: case 0x201E: case 0xAB: case 0xBB: return '"';
    case 0x2022: case 0xB7: return '*';
    case 0x2026: return '.';
    }
    return '?';
}

size_t iconv(iconv_t cd, char **restrict in, size_t *restrict inleft, char **restrict out, size_t *restrict outleft)
{
    struct conversion *c = cd;
    size_t changed = 0;
    int skipped = 0;

    if (!in || !*in) {
        c->start = 1;
        c->started = 0;
        return 0;
    }
    while (*inleft > 0) {
        unsigned char buf[4];
        uint32_t code;
        int n = decode(&c->from, (const unsigned char *) *in, *inleft, &code), m;

        if (n == INCOMPLETE) {
            errno = EINVAL;
            return (size_t) -1;
        }
        if (n == INVALID) {
            if (!c->ignore) {
                errno = EILSEQ;
                return (size_t) -1;
            }
            n = c->from.kind == UTF32 ? 4 : c->from.kind == UTF16 || c->from.kind == UCS2 ? 2 : 1;
            skipped = 1;
            goto next;
        }
        if (c->start && c->from.mark && (code == 0xFEFF || code == (c->from.kind == UTF16 ? 0xFFFEu : 0xFFFE0000u))) {
            if (code != 0xFEFF)
                c->from.big = !c->from.big;
            goto next;
        }
        if (c->to.mark && !c->started) {
            m = encode(&c->to, 0xFEFF, buf);
            if (*outleft < (size_t) m)
                goto full;
            memcpy(*out, buf, (size_t) m);
            *out += m;
            *outleft -= (size_t) m;
            c->started = 1;
        }
        m = encode(&c->to, code, buf);
        if (m == 0 && c->translit) {
            m = encode(&c->to, similar(code), buf);
            changed++;
        }
        if (m == 0) {
            if (!c->ignore) {
                errno = EILSEQ;
                return (size_t) -1;
            }
            skipped = 1;
            goto next;
        }
        if (*outleft < (size_t) m)
            goto full;
        memcpy(*out, buf, (size_t) m);
        *out += m;
        *outleft -= (size_t) m;
next:
        c->start = 0;
        *in += n;
        *inleft -= (size_t) n;
    }
    if (skipped) {
        errno = EILSEQ;
        return (size_t) -1;
    }
    return changed;

full:
    errno = E2BIG;
    return (size_t) -1;
}
