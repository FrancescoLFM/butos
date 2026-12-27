/*
 * Locales: the names are accepted, for the message catalogs (gettext.c) and
 * for programs that look at them, but the behaviour is always that of "C" with
 * UTF-8, except for the names of days and months, which are also in Italian.
 */

#include <langinfo.h>
#include <limits.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "../internal/libc.h"
#include "../internal/lock.h"

#define NCAT        LC_ALL
#define NAME_LEN    32

static struct lconv c_lconv = {
    ".", "", "", "", "", "", "", "", "", "",
    CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX,
    CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX,
};

static const char *const cat_names[NCAT] = {
    "LC_CTYPE", "LC_NUMERIC", "LC_TIME", "LC_COLLATE", "LC_MONETARY", "LC_MESSAGES"
};
static char current[NCAT][NAME_LEN] = { "C", "C", "C", "C", "C", "C" };
static volatile int lock;
/* Catalogs have to be looked up again */
int _nl_msg_cat_cntr;

/* "ll", "ll_CC", either with ".UTF-8" and "@something" */
static int valid(const char *name)
{
    const char *dot = strchr(name, '.');
    size_t len = strlen(name);

    if (!strcmp(name, "C") || !strcmp(name, "POSIX"))
        return 1;
    if (len >= NAME_LEN || strpbrk(name, "/;= "))
        return 0;
    if (dot && strncasecmp(dot + 1, "UTF-8", 5) && strncasecmp(dot + 1, "UTF8", 4))
        return 0;
    if (!strncmp(name, "C.", 2))
        return 1;
    len = strcspn(name, "._@");
    return (len == 2 || len == 3) && strspn(name, "abcdefghijklmnopqrstuvwxyz") == len;
}

/* The name that the environment gives to a category */
static const char *from_env(int cat)
{
    const char *s = getenv("LC_ALL");

    if (!s || !*s)
        s = getenv(cat_names[cat]);
    if (!s || !*s)
        s = getenv("LANG");
    return s && *s ? s : "C";
}

static void put(int cat, const char *name)
{
    if (!strcmp(name, "POSIX") || !strncmp(name, "C.", 2))
        name = "C";
    strcpy(current[cat], name);
}

const char *__locale_name(int cat)
{
    return current[cat];
}

char *setlocale(int cat, const char *name)
{
    static char all[NCAT * (NAME_LEN + 16)];
    char names[NCAT][NAME_LEN];
    int from = cat == LC_ALL ? 0 : cat, to = cat == LC_ALL ? NCAT : cat + 1, same = 1;
    char *p = all;

    if (cat < 0 || cat > LC_ALL)
        return NULL;
    LOCK(&lock);
    if (name) {
        for (int i = from; i < to; i++) {
            const char *one = *name ? name : from_env(i);
            size_t len = strlen(one);

            /* What LC_ALL returned when they weren't all the same */
            if (cat == LC_ALL && strchr(one, '=')) {
                const char *at = strstr(one, cat_names[i]);

                if (!at || at[strlen(cat_names[i])] != '=')
                    goto bad;
                one = at + strlen(cat_names[i]) + 1;
                len = strcspn(one, ";");
            }
            if (len >= NAME_LEN)
                goto bad;
            memcpy(names[i], one, len);
            names[i][len] = '\0';
            if (!valid(names[i]))
                goto bad;
        }
        for (int i = from; i < to; i++)
            put(i, names[i]);
        _nl_msg_cat_cntr++;
    }
    if (cat != LC_ALL) {
        UNLOCK(&lock);
        return current[cat];
    }
    for (int i = 1; i < NCAT; i++)
        same = same && !strcmp(current[i], current[0]);
    if (same)
        strcpy(all, current[0]);
    else
        for (int i = 0; i < NCAT; i++)
            p += sprintf(p, "%s%s=%s", i ? ";" : "", cat_names[i], current[i]);
    UNLOCK(&lock);
    return all;

bad:
    UNLOCK(&lock);
    return NULL;
}

struct lconv *localeconv(void)
{
    return &c_lconv;
}

/* All the objects are the same one */
locale_t newlocale(int mask, const char *name, locale_t base)
{
    (void) mask;
    (void) base;
    return !*name || valid(name) ? (locale_t) &c_lconv : (locale_t) 0;
}

locale_t uselocale(locale_t l)
{
    (void) l;
    return LC_GLOBAL_LOCALE;
}

void freelocale(locale_t l)
{
    (void) l;
}

locale_t duplocale(locale_t l)
{
    return l;
}

static const char *const time_c[] = {
    "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday",
    "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat",
    "January", "February", "March", "April", "May", "June", "July", "August", "September", "October",
    "November", "December",
    "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
    "AM", "PM", "%a %b %e %H:%M:%S %Y", "%m/%d/%y", "%H:%M:%S", "%I:%M:%S %p",
};
static const char *const time_it[] = {
    "domenica", "lunedì", "martedì", "mercoledì", "giovedì", "venerdì", "sabato",
    "dom", "lun", "mar", "mer", "gio", "ven", "sab",
    "gennaio", "febbraio", "marzo", "aprile", "maggio", "giugno", "luglio", "agosto", "settembre", "ottobre",
    "novembre", "dicembre",
    "gen", "feb", "mar", "apr", "mag", "giu", "lug", "ago", "set", "ott", "nov", "dic",
    "", "", "%a %e %b %Y, %H:%M:%S", "%d/%m/%Y", "%H:%M:%S", "%H:%M:%S",
};

char *nl_langinfo(nl_item item)
{
    if (item >= DAY_1 && item < DAY_1 + (int) (sizeof time_c / sizeof time_c[0])) {
        const char *name = current[LC_TIME];
        int it = !strncmp(name, "it", 2) && !(name[2] >= 'a' && name[2] <= 'z');

        return (char *) (it ? time_it : time_c)[item - DAY_1];
    }
    switch (item) {
    case CODESET: return "UTF-8";
    case RADIXCHAR: return ".";
    case YESEXPR: return "^[yYsS]";
    case NOEXPR: return "^[nN]";
    }
    return "";
}

char *nl_langinfo_l(nl_item item, locale_t l)
{
    (void) l;
    return nl_langinfo(item);
}
