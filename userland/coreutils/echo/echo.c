/*
 * echo [-n] [string...]: XSI echo. No options except a leading -n (no
 * trailing newline); the escapes \a \b \c \f \n \r \t \v \\ \0ooo are
 * always interpreted, \c stops all output.
 */

#include <stdio.h>
#include <string.h>
#include "cu.h"

/* Prints s with escapes: 1 when \c was seen */
static int put_escaped(const char *s)
{
    for (; *s; s++) {
        int c = (unsigned char) *s;
        if (c != '\\' || s[1] == '\0') {
            putchar(c);
            continue;
        }
        switch (*++s) {
        case 'a': c = '\a'; break;
        case 'b': c = '\b'; break;
        case 'c': return 1;
        case 'f': c = '\f'; break;
        case 'n': c = '\n'; break;
        case 'r': c = '\r'; break;
        case 't': c = '\t'; break;
        case 'v': c = '\v'; break;
        case '\\': c = '\\'; break;
        case '0':
            c = 0;
            for (int i = 0; i < 3 && s[1] >= '0' && s[1] <= '7'; i++)
                c = c * 8 + (*++s - '0');
            break;
        default:
            putchar('\\');
            c = (unsigned char) *s;
            break;
        }
        putchar(c);
    }
    return 0;
}

int main(int argc, char *argv[])
{
    int newline = 1, i = 1;

    if (argc > 1 && strcmp(argv[1], "-n") == 0) {
        newline = 0;
        i++;
    }
    for (; i < argc; i++) {
        if (put_escaped(argv[i]))
            return cu_finish(0);
        if (i + 1 < argc)
            putchar(' ');
    }
    if (newline)
        putchar('\n');
    return cu_finish(0);
}
