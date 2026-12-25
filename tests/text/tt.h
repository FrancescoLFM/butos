/* Shared helpers of the text tool tests (on top of tests/lib/prog.h) */
#ifndef TT_H
#define TT_H

#include <sys/stat.h>
#include "prog.h"

#ifndef BIN
#define BIN "/usr/bin/"     /* host runs of the tests override it */
#endif

static __attribute__((unused)) char *tt_read(const char *path)
{
    int fd = open(path, O_RDONLY);
    char *s;

    if (fd < 0)
        return strdup("<missing>");
    s = prog_slurp(fd);
    close(fd);
    return s;
}

/* Checks the contents of a file */
static __attribute__((unused)) void tt_expect_file(int line, const char *path, const char *want)
{
    char *got = tt_read(path);

    prog_checks++;
    if (strcmp(got, want) != 0) {
        prog_failed++;
        printf("FAIL line %d: %s is [%s], expected [%s]\n", line, path, got, want);
    }
    free(got);
}

/* Writes binary data (may contain NUL bytes) */
static __attribute__((unused)) int tt_write_bin(const char *path, const char *data, size_t len)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);

    if (fd < 0)
        return -1;
    (void) !write(fd, data, len);
    return close(fd);
}

#define WRITE_BIN(path, lit) tt_write_bin(path, lit, sizeof(lit) - 1)

static int tt_cmpline(const void *a, const void *b)
{
    return strcmp(*(char *const *) a, *(char *const *) b);
}

/* Like EXPECT_OUT, but the lines of stdout are sorted first (for find) */
static __attribute__((unused)) int tt_expect_sorted(int line, const char *expected, int status, const char *input,
                                                   char *const argv[])
{
    struct prog_result res;
    char *lines[1024], *joined;
    int n = 0, ok;
    size_t len = 0;

    prog_checks++;
    if (prog_run(argv, input, &res) < 0) {
        prog_failed++;
        printf("FAIL line %d: can't run %s\n", line, argv[0]);
        return 0;
    }
    joined = malloc(strlen(res.out) + 2);
    for (char *s = res.out; *s && n < 1024;) {
        char *nl = strchr(s, '\n');

        lines[n++] = s;
        if (nl == NULL)
            break;
        *nl = '\0';
        s = nl + 1;
    }
    qsort(lines, (size_t) n, sizeof(*lines), tt_cmpline);
    joined[0] = '\0';
    for (int i = 0; i < n; i++) {
        size_t l = strlen(lines[i]);

        memcpy(joined + len, lines[i], l);
        len += l;
        joined[len++] = '\n';
        joined[len] = '\0';
    }
    ok = res.status == status && strcmp(joined, expected) == 0;
    if (!ok) {
        prog_failed++;
        printf("FAIL line %d: %s", line, argv[0]);
        for (int i = 1; argv[i] != NULL; i++)
            printf(" '%s'", argv[i]);
        printf("\n  status %d (expected %d)\n  sorted stdout: [%s]\n  expected: [%s]\n  stderr: [%s]\n",
               res.status, status, joined, expected, res.err);
    }
    free(joined);
    prog_free(&res);
    return ok;
}

#define EXPECT_SORTED(expected, status, input, ...) \
    tt_expect_sorted(__LINE__, expected, status, input, (char *const[]){ __VA_ARGS__, NULL })

#define EXPECT_FILE(path, want) tt_expect_file(__LINE__, path, want)

#endif
