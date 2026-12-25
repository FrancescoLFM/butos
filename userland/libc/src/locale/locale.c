/* Locale: only "C"/"POSIX" (UTF-8 passes through) */

#include <locale.h>
#include <langinfo.h>
#include <string.h>
#include <limits.h>

static struct lconv c_lconv = {
    ".", "", "", "", "", "", "", "", "", "",
    CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX,
    CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX, CHAR_MAX,
};

char *setlocale(int cat, const char *name)
{
    if (cat < 0 || cat > LC_ALL)
        return NULL;
    if (!name || !*name || !strcmp(name, "C") || !strcmp(name, "POSIX") ||
        !strcmp(name, "C.UTF-8") || !strcmp(name, "C.utf8"))
        return "C";
    return NULL;
}

struct lconv *localeconv(void)
{
    return &c_lconv;
}

locale_t newlocale(int mask, const char *name, locale_t base)
{
    (void) mask;
    (void) base;
    return setlocale(LC_ALL, name) ? (locale_t) &c_lconv : (locale_t) 0;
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

char *nl_langinfo(nl_item item)
{
    switch (item) {
    case CODESET: return "UTF-8";
    case RADIXCHAR: return ".";
    case THOUSEP: return "";
    case D_T_FMT: return "%a %b %e %H:%M:%S %Y";
    case D_FMT: return "%m/%d/%y";
    case T_FMT: return "%H:%M:%S";
    case T_FMT_AMPM: return "%I:%M:%S %p";
    case AM_STR: return "AM";
    case PM_STR: return "PM";
    case YESEXPR: return "^[yY]";
    case NOEXPR: return "^[nN]";
    case CRNCYSTR: return "";
    }
    return "";
}
