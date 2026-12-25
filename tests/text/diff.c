/* diff: exact normal/unified/context/ed output, options, -r, and a
   roundtrip: applying diff -u output to file1 must give file2 */
#include <dirent.h>
#include "tt.h"

#define D BIN "diff"
#define D1 "data/d1.txt"
#define D2 "data/d2.txt"

/* Applies a unified diff to old; returns the new text (malloc) or NULL */
static char *apply_unified(const char *old, const char *patch)
{
    const char *lines[512];
    int n = 0;
    size_t cap = strlen(old) + strlen(patch) + 1, len = 0;
    char *out = malloc(cap);
    int cur = 0;        /* next old line to copy */
    int in_hunk = 0;
    const char *p = patch;

    for (const char *s = old; *s && n < 512;) {
        lines[n++] = s;
        s = strchr(s, '\n');
        if (s == NULL)
            break;
        s++;
    }
#define LINELEN(s) (strchr(s, '\n') ? (size_t) (strchr(s, '\n') - (s)) + 1 : strlen(s))
#define EMIT(s, l) do { memcpy(out + len, s, l); len += l; } while (0)
    while (*p) {
        size_t l = LINELEN(p);

        if (!in_hunk && strncmp(p, "@@ -", 4) != 0) {
            p += l;     /* --- and +++ headers */
            continue;
        }
        if (strncmp(p, "@@ -", 4) == 0) {
            in_hunk = 1;
            int a = atoi(p + 4), start = a > 0 ? a - 1 : 0;
            const char *comma = strchr(p + 4, ',');
            const char *space = strchr(p + 4, ' ');

            if (comma != NULL && comma < space && atoi(comma + 1) == 0)
                start = a;      /* -a,0: insertion after line a */
            while (cur < start && cur < n) {
                EMIT(lines[cur], LINELEN(lines[cur]));
                cur++;
            }
        } else if (*p == ' ' || *p == '-') {
            if (cur >= n || strncmp(lines[cur], p + 1, l - 1) != 0) {
                free(out);
                return NULL;
            }
            if (*p == ' ')
                EMIT(p + 1, l - 1);
            cur++;
        } else if (*p == '+') {
            EMIT(p + 1, l - 1);
        }
        p += l;
    }
    while (cur < n) {
        EMIT(lines[cur], LINELEN(lines[cur]));
        cur++;
    }
    out[len] = '\0';
    return out;
}

static unsigned rnd = 12345;

static unsigned next_rand(void)
{
    rnd = rnd * 1103515245u + 12345u;
    return (rnd >> 16) & 0x7fff;
}

static char *random_text(int n)
{
    char *s = malloc((size_t) n * 2 + 1);

    for (int i = 0; i < n; i++) {
        s[2 * i] = (char) ('a' + next_rand() % 4);
        s[2 * i + 1] = '\n';
    }
    s[2 * n] = '\0';
    return s;
}

static void roundtrip(int iter)
{
    char *a = random_text((int) (next_rand() % 40)), *b = random_text((int) (next_rand() % 40));
    char *argv[] = { D, "-u", "/tmp/rt1.txt", "/tmp/rt2.txt", NULL };
    struct prog_result r;
    char *got;

    prog_write_file("/tmp/rt1.txt", a);
    prog_write_file("/tmp/rt2.txt", b);
    prog_checks++;
    if (prog_run(argv, NULL, &r) < 0) {
        prog_failed++;
        printf("FAIL roundtrip %d: can't run diff\n", iter);
        return;
    }
    got = apply_unified(a, r.out);
    if (got == NULL || strcmp(got, b) != 0 || r.status != (strcmp(a, b) != 0)) {
        prog_failed++;
        printf("FAIL roundtrip %d: status %d, diff:\n%s", iter, r.status, r.out);
    }
    free(got);
    prog_free(&r);
    free(a);
    free(b);
}

int main(void)
{
    EXPECT_OUT("2c2\n< b\n---\n> B\n13c13\n< m\n---\n> M\n14a15\n> o\n", 1, NULL, D, D1, D2);
    EXPECT_OUT("--- old\n+++ new\n@@ -1,5 +1,5 @@\n a\n-b\n+B\n c\n d\n e\n@@ -10,5 +10,6 @@\n j\n k\n l\n-m\n+M\n"
               " n\n+o\n", 1, NULL, D, "-u", "-L", "old", "-L", "new", D1, D2);
    EXPECT_OUT("--- old\n+++ new\n@@ -1,3 +1,3 @@\n a\n-b\n+B\n c\n@@ -12,3 +12,4 @@\n l\n-m\n+M\n n\n+o\n", 1, NULL,
               D, "-U1", "-L", "old", "-L", "new", D1, D2);
    EXPECT_OUT("--- old\n+++ new\n@@ -1,14 +1,15 @@\n a\n-b\n+B\n c\n d\n e\n f\n g\n h\n i\n j\n k\n l\n-m\n+M\n"
               " n\n+o\n", 1, NULL, D, "-U", "10", "-L", "old", "-L", "new", D1, D2);
    EXPECT_OUT("*** old\n--- new\n***************\n*** 1,5 ****\n  a\n! b\n  c\n  d\n  e\n--- 1,5 ----\n  a\n! B\n  c\n"
               "  d\n  e\n***************\n*** 10,14 ****\n  j\n  k\n  l\n! m\n  n\n--- 10,15 ----\n  j\n  k\n  l\n"
               "! M\n  n\n+ o\n", 1, NULL, D, "-c", "-L", "old", "-L", "new", D1, D2);
    EXPECT_OUT("14a\no\n.\n13c\nM\n.\n2c\nB\n.\n", 1, NULL, D, "-e", D1, D2);
    EXPECT_OUT("", 0, NULL, D, D1, D1);
    EXPECT_OUT("Files data/d1.txt and data/d2.txt differ\n", 1, NULL, D, "-q", D1, D2);
    EXPECT_OUT("Files data/d1.txt and data/d1.txt are identical\n", 0, NULL, D, "-s", D1, D1);
    EXPECT_OUT(NULL, 2, NULL, D, D1, "/no/such/file");
    /* stdin, insertions/deletions at the edges, missing newline */
    prog_write_file("/tmp/da.txt", "a\nb\nc\n");
    EXPECT_OUT("0a1\n> x\n", 1, "x\na\nb\nc\n", D, "/tmp/da.txt", "-");
    prog_write_file("/tmp/db.txt", "x\na\nb\n");
    EXPECT_OUT("0a1\n> x\n3d3\n< c\n", 1, NULL, D, "/tmp/da.txt", "/tmp/db.txt");
    EXPECT_OUT("--- a\n+++ b\n@@ -1,3 +1,3 @@\n+x\n a\n b\n-c\n", 1, NULL, D, "-u", "-L", "a", "-L", "b",
               "/tmp/da.txt", "/tmp/db.txt");
    prog_write_file("/tmp/db.txt", "a\nb\nc");
    EXPECT_OUT("3c3\n< c\n---\n> c\n\\ No newline at end of file\n", 1, NULL, D, "/tmp/da.txt", "/tmp/db.txt");
    prog_write_file("/tmp/db.txt", "");
    EXPECT_OUT("--- a\n+++ b\n@@ -1,3 +0,0 @@\n-a\n-b\n-c\n", 1, NULL, D, "-u", "-L", "a", "-L", "b",
               "/tmp/da.txt", "/tmp/db.txt");
    /* whitespace and case */
    prog_write_file("/tmp/db.txt", "A\nb  \nc\n");
    EXPECT_OUT("", 0, NULL, D, "-ib", "/tmp/da.txt", "/tmp/db.txt");
    EXPECT_OUT("1c1\n< a\n---\n> A\n", 1, NULL, D, "-b", "/tmp/da.txt", "/tmp/db.txt");
    prog_write_file("/tmp/db.txt", "a\n b\nc\n");
    EXPECT_OUT("", 0, NULL, D, "-w", "/tmp/da.txt", "/tmp/db.txt");
    EXPECT_OUT("2c2\n< b\n---\n>  b\n", 1, NULL, D, "-b", "/tmp/da.txt", "/tmp/db.txt");
    /* directories */
    mkdir("/tmp/dr1", 0755);
    mkdir("/tmp/dr2", 0755);
    mkdir("/tmp/dr1/sub", 0755);
    mkdir("/tmp/dr2/sub", 0755);
    prog_write_file("/tmp/dr1/same", "s\n");
    prog_write_file("/tmp/dr2/same", "s\n");
    prog_write_file("/tmp/dr1/only1", "1\n");
    prog_write_file("/tmp/dr1/sub/f", "old\n");
    prog_write_file("/tmp/dr2/sub/f", "new\n");
    EXPECT_OUT("Only in /tmp/dr1: only1\nCommon subdirectories: /tmp/dr1/sub and /tmp/dr2/sub\n", 1, NULL, D,
               "/tmp/dr1", "/tmp/dr2");
    EXPECT_OUT("Only in /tmp/dr1: only1\ndiff -r /tmp/dr1/sub/f /tmp/dr2/sub/f\n1c1\n< old\n---\n> new\n", 1, NULL,
               D, "-r", "/tmp/dr1", "/tmp/dr2");
    EXPECT_OUT("Only in /tmp/dr1: only1\nFiles /tmp/dr1/sub/f and /tmp/dr2/sub/f differ\n", 1, NULL, D, "-rq",
               "/tmp/dr1", "/tmp/dr2");
    EXPECT_OUT("1c1\n< old\n---\n> new\n", 1, NULL, D, "/tmp/dr1/sub/f", "/tmp/dr2/sub");
    unlink("/tmp/dr1/sub/f");
    unlink("/tmp/dr2/sub/f");
    unlink("/tmp/dr1/same");
    unlink("/tmp/dr2/same");
    unlink("/tmp/dr1/only1");
    rmdir("/tmp/dr1/sub");
    rmdir("/tmp/dr2/sub");
    rmdir("/tmp/dr1");
    rmdir("/tmp/dr2");
    /* random roundtrips */
    for (int i = 0; i < 40; i++)
        roundtrip(i);
    unlink("/tmp/da.txt");
    unlink("/tmp/db.txt");
    unlink("/tmp/rt1.txt");
    unlink("/tmp/rt2.txt");
    return prog_done("diff");
}
