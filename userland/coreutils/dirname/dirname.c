/* dirname string (POSIX algorithm) */

#include <stdio.h>
#include <string.h>
#include "cu.h"

int main(int argc, char *argv[])
{
    char *s;
    size_t n;
    int i = 1;

    if (argc > 1 && strcmp(argv[1], "--") == 0)
        i++;
    if (argc - i != 1)
        cu_usage(1, "dirname string");
    s = argv[i];
    n = strlen(s);
    /* Strip trailing slashes, then the last component, then the slashes before it */
    while (n > 1 && s[n - 1] == '/')
        n--;
    if (n == 1 && s[0] == '/') {
        puts("/");
        return 0;
    }
    while (n > 0 && s[n - 1] != '/')
        n--;
    if (n == 0) {
        puts(".");
        return 0;
    }
    while (n > 1 && s[n - 1] == '/')
        n--;
    printf("%.*s\n", (int) n, s);
    return 0;
}
