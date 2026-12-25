/*
 * c99: the POSIX C compiler interface, on top of /usr/bin/tcc.
 *
 * tcc already understands -c -D -E -g -I -L -o -s -U -l (with the argument
 * attached or separate); only "-O optlevel" with a separate argument needs
 * rewriting ("-O 1" -> "-O1"). -std=c99 is added in front.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TCC_PATH "/usr/bin/tcc"

static int is_optlevel(const char *s)
{
    if (*s == '\0')
        return 0;
    for (; *s != '\0'; s++)
        if (*s < '0' || *s > '9')
            return 0;
    return 1;
}

int main(int argc, char **argv)
{
    char **args = malloc(((size_t) argc + 2) * sizeof(*args));
    int n = 0;

    if (args == NULL) {
        perror("c99");
        return 1;
    }
    args[n++] = "tcc";
    args[n++] = "-std=c99";
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--") == 0) {
            /* operands only from here on */
            while (++i < argc)
                args[n++] = argv[i];
            break;
        }
        if (strcmp(argv[i], "-O") == 0 && i + 1 < argc && is_optlevel(argv[i + 1])) {
            size_t len = strlen(argv[i + 1]) + 3;
            char *opt = malloc(len);

            if (opt == NULL) {
                perror("c99");
                return 1;
            }
            snprintf(opt, len, "-O%s", argv[++i]);
            args[n++] = opt;
            continue;
        }
        args[n++] = argv[i];
    }
    args[n] = NULL;
    execv(TCC_PATH, args);
    fprintf(stderr, "c99: %s: %s\n", TCC_PATH, strerror(errno));
    return 127;
}
