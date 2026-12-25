/* rev [file...]: reverse the characters (UTF-8 sequences kept whole) of
   every line */

#include <stdio.h>
#include <stdlib.h>
#include "cu.h"

static void rev_line(char *s, size_t n)
{
    size_t end = n;

    while (end > 0) {
        size_t start = end - 1;
        /* Back over UTF-8 continuation bytes */
        while (start > 0 && ((unsigned char) s[start] & 0xc0) == 0x80)
            start--;
        fwrite(s + start, 1, end - start, stdout);
        end = start;
    }
}

int main(int argc, char *argv[])
{
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;
    int status = 0, i = 1;

    if (argc > 1 && argv[1][0] == '-' && argv[1][1] == '-' && argv[1][2] == '\0')
        i++;
    if (i >= argc)
        argv[--i] = "-";
    for (; i < argc; i++) {
        FILE *f = cu_fopen_in(argv[i]);
        if (f == NULL) {
            status = 1;
            continue;
        }
        while ((n = getline(&line, &cap, f)) > 0) {
            int nl = line[n - 1] == '\n';
            rev_line(line, (size_t) n - (size_t) nl);
            if (nl)
                putchar('\n');
        }
        cu_fclose_in(f);
    }
    free(line);
    return cu_finish(status);
}
