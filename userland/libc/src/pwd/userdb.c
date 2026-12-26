#include <stdlib.h>
#include <string.h>
#include "../internal/userdb.h"

int __userdb_line(FILE *f, char *buf, size_t size)
{
    while (fgets(buf, (int) size, f)) {
        size_t l = strlen(buf);
        int c;

        if (l > 0 && buf[l - 1] == '\n') {
            buf[l - 1] = 0;
            return 1;
        }
        if (l + 1 < size)
            return 1;               /* last line, without a newline */
        while ((c = getc(f)) != EOF && c != '\n')
            ;
    }
    return 0;
}

int __userdb_split(char *line, char **fields, int max)
{
    int n = 0;

    while (n < max) {
        fields[n++] = line;
        line = strchr(line, ':');
        if (!line)
            break;
        *line++ = 0;
    }
    return n;
}

int __userdb_id(const char *s, unsigned *id)
{
    char *end;

    if (*s < '0' || *s > '9' || strlen(s) > 10)
        return 0;
    *id = (unsigned) strtoull(s, &end, 10);
    return !*end && strtoull(s, NULL, 10) < 0xffffffffull;
}
