/*
 * Helper run by the libc tests:
 *   helper exit N           exits with N
 *   helper env NAME VALUE   exits 0 if getenv(NAME) is VALUE (VALUE "-" = unset)
 *   helper echo ARGS...     prints the arguments separated by spaces
 *   helper cat              copies stdin to stdout
 *   helper ppid             prints the parent pid
 *   helper abort            calls abort()
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    int i, c;

    if (argc < 2)
        return 100;
    if (!strcmp(argv[1], "exit") && argc > 2)
        return atoi(argv[2]);
    if (!strcmp(argv[1], "env") && argc > 3) {
        const char *v = getenv(argv[2]);
        if (!strcmp(argv[3], "-"))
            return v != NULL;
        return !(v && !strcmp(v, argv[3]));
    }
    if (!strcmp(argv[1], "echo")) {
        for (i = 2; i < argc; i++)
            printf("%s%s", argv[i], i + 1 < argc ? " " : "");
        putchar('\n');
        return 0;
    }
    if (!strcmp(argv[1], "cat")) {
        while ((c = getchar()) != EOF)
            putchar(c);
        return 0;
    }
    if (!strcmp(argv[1], "ppid")) {
        printf("%d\n", (int) getppid());
        return 0;
    }
    if (!strcmp(argv[1], "abort"))
        abort();
    return 101;
}
