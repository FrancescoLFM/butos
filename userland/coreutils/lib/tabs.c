/* Tab stop lists of expand and unexpand: "n" or "a,b,c" (also blanks) */

#include <err.h>
#include <stdlib.h>
#include <string.h>
#include "cu.h"

int cu_parse_tabs(const char *s, struct cu_tabs *t)
{
    const char *p = s;

    t->n = 0;
    while (*p) {
        char *end;
        long v = strtol(p, &end, 10);
        if (end == p || v <= 0 || t->n >= CU_TABS_MAX ||
            (t->n > 0 && v <= t->stops[t->n - 1]))
            return -1;
        t->stops[t->n++] = v;
        p = end;
        if (*p == ',' || *p == ' ')
            p++;
        else if (*p)
            return -1;
    }
    return t->n > 0 ? 0 : -1;
}

long cu_next_tab(const struct cu_tabs *t, long col)
{
    if (t->n == 1)
        return col + t->stops[0] - col % t->stops[0];
    for (int i = 0; i < t->n; i++)
        if (t->stops[i] > col)
            return t->stops[i];
    return col + 1;     /* past the last stop: one blank */
}
