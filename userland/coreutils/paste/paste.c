/*
 * paste [-s] [-d list] file...: join corresponding lines of the files
 * with tabs (or the characters of list, used circularly; \n \t \\ \0
 * escapes). -s joins all the lines of each file instead. "-" is stdin.
 */

#include <err.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

static char *delims;
static size_t ndelims;

/* Decodes the escapes of the -d list; \0 means "no delimiter" (stored as 0) */
static void parse_delims(const char *s)
{
    delims = cu_xmalloc(strlen(s) + 1);
    ndelims = 0;
    for (; *s; s++) {
        char c = *s;
        if (c == '\\' && s[1]) {
            s++;
            c = *s == 'n' ? '\n' : *s == 't' ? '\t' : *s == '0' ? '\0' : *s;
        }
        delims[ndelims++] = c;
    }
    if (ndelims == 0)
        errx(1, "empty delimiter list");
}

static void put_delim(size_t k)
{
    char c = delims[k % ndelims];

    if (c)
        putchar(c);
}

/* Reads a line without its newline: 0 at EOF */
static int get_line(FILE *f, char **line, size_t *cap, size_t *len)
{
    ssize_t n;

    if (f == NULL || (n = getline(line, cap, f)) <= 0)
        return 0;
    if ((*line)[n - 1] == '\n')
        n--;
    *len = (size_t) n;
    return 1;
}

int main(int argc, char *argv[])
{
    int c, serial = 0, nf, status = 0;
    FILE **files;
    char *line = NULL;
    size_t cap = 0, len;

    while ((c = getopt(argc, argv, "d:s")) != -1) {
        if (c == 'd')
            parse_delims(optarg);
        else if (c == 's')
            serial = 1;
        else
            cu_usage(1, "paste [-s] [-d list] file...");
    }
    if (delims == NULL)
        parse_delims("\\t");
    if (optind >= argc)
        argv[--optind] = "-";
    nf = argc - optind;
    files = cu_xmalloc((size_t) nf * sizeof *files);
    for (int i = 0; i < nf; i++) {
        files[i] = cu_fopen_in(argv[optind + i]);
        if (files[i] == NULL)
            status = 1;
    }

    if (serial) {
        for (int i = 0; i < nf; i++) {
            size_t k = 0;
            int any = 0;
            if (files[i] == NULL)
                continue;
            while (get_line(files[i], &line, &cap, &len)) {
                if (any)
                    put_delim(k++);
                fwrite(line, 1, len, stdout);
                any = 1;
            }
            putchar('\n');
            cu_fclose_in(files[i]);
            files[i] = NULL;
        }
    } else {
        for (;;) {
            int got = 0;
            /* Output of this row is buffered until we know a file had data */
            char *row = NULL;
            size_t rowlen = 0;
            FILE *mem = open_memstream(&row, &rowlen);
            for (int i = 0; i < nf; i++) {
                if (files[i] != NULL && get_line(files[i], &line, &cap, &len)) {
                    fwrite(line, 1, len, mem);
                    got = 1;
                }
                if (i + 1 < nf) {
                    char d = delims[(size_t) i % ndelims];
                    if (d)
                        fputc(d, mem);
                }
            }
            fclose(mem);
            if (got) {
                fwrite(row, 1, rowlen, stdout);
                putchar('\n');
            }
            free(row);
            if (!got)
                break;
        }
        for (int i = 0; i < nf; i++)
            if (files[i] != NULL)
                cu_fclose_in(files[i]);
    }
    free(line);
    return cu_finish(status);
}
