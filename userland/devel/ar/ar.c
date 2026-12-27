/*
 * ar: create and list static libraries, on top of "tcc -ar".
 *
 *   ar rcs libfoo.a a.o b.o     create (or rewrite) the archive
 *   ar t libfoo.a               list the members
 *   ar x libfoo.a               extract every member
 *   ar s libfoo.a               nothing to do: the archive always has an index
 *
 * The key may start with '-'. Operations r, q (same as r), t, x, s; modifiers
 * c, s, u, v. Limitation of tcc -ar: r/q write an archive holding exactly the
 * named files (members of an existing archive are not kept); d, m, p and the
 * positioning modifiers are not supported.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TCC_PATH "/usr/bin/tcc"

static int usage(void)
{
    fprintf(stderr, "usage: ar [-]{r|q|t|x|s}[cuvs] archive [file...]\n");
    return 1;
}

int main(int argc, char **argv)
{
    const char *key;
    char op = 0, flags[8], **args;
    int n = 0, nf = 0;

    if (argc < 3)
        return usage();
    key = argv[1];
    if (*key == '-')
        key++;
    for (const char *k = key; *k != '\0'; k++) {
        switch (*k) {
        case 'r': case 'q': case 't': case 'x':
            if (op != 0 && op != *k)
                return usage();
            op = *k;
            break;
        case 's':
        case 'c':
        case 'u':
        case 'v':
            break;
        case 'd': case 'm': case 'p': case 'a': case 'b': case 'i':
            fprintf(stderr, "ar: '%c' is not supported\n", *k);
            return 1;
        default:
            return usage();
        }
    }

    if (op == 0) {
        /* only 's' (ranlib): tcc -ar always writes the symbol index */
        if (strchr(key, 's') == NULL)
            return usage();
        if (access(argv[2], R_OK) != 0) {
            fprintf(stderr, "ar: %s: %s\n", argv[2], strerror(errno));
            return 1;
        }
        return 0;
    }

    flags[nf++] = '-';
    flags[nf++] = op == 'q' ? 'r' : op;
    if (op == 'r' || op == 'q')
        flags[nf++] = 'c';
    if (strchr(key, 'v') != NULL)
        flags[nf++] = 'v';
    flags[nf] = '\0';

    args = malloc(((size_t) argc + 2) * sizeof(*args));
    if (args == NULL) {
        perror("ar");
        return 1;
    }
    args[n++] = "tcc";
    args[n++] = "-ar";
    args[n++] = flags;
    for (int i = 2; i < argc; i++)
        args[n++] = argv[i];
    args[n] = NULL;
    execv(TCC_PATH, args);
    fprintf(stderr, "ar: %s: %s\n", TCC_PATH, strerror(errno));
    return 127;
}
