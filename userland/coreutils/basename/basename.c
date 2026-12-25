/* basename string [suffix] (POSIX algorithm) */

#include <stdio.h>
#include <string.h>
#include "cu.h"

int main(int argc, char *argv[])
{
    char *s, *base;
    size_t len, slen;
    int i = 1;

    if (argc > 1 && strcmp(argv[1], "--") == 0)
        i++;
    if (argc - i < 1 || argc - i > 2)
        cu_usage(1, "basename string [suffix]");
    s = argv[i];
    if (*s == '\0') {
        puts("");
        return 0;
    }
    base = cu_base(s);
    len = strlen(base);
    if (argc - i == 2 && strcmp(base, "/") != 0) {
        slen = strlen(argv[i + 1]);
        if (slen < len && strcmp(base + len - slen, argv[i + 1]) == 0)
            base[len - slen] = '\0';
    }
    puts(base);
    return 0;
}
