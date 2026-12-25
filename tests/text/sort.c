/* sort: default order, keys, numeric types, stability, -u -c -m -o */
#include "tt.h"

#define S BIN "sort"

int main(void)
{
    const char *t = "b 10 x\na 2 y\nc 2 a\nB -3 z\na 10 b\n  d 1.5 q\n";

    EXPECT_OUT("  d 1.5 q\nB -3 z\na 10 b\na 2 y\nb 10 x\nc 2 a\n", 0, t, S);
    EXPECT_OUT("c 2 a\nb 10 x\na 2 y\na 10 b\nB -3 z\n  d 1.5 q\n", 0, t, S, "-r");
    EXPECT_OUT("  d 1.5 q\na 10 b\na 2 y\nB -3 z\nb 10 x\nc 2 a\n", 0, t, S, "-f");
    EXPECT_OUT("B -3 z\n  d 1.5 q\na 2 y\nc 2 a\na 10 b\nb 10 x\n", 0, t, S, "-k2n");
    EXPECT_OUT("a 10 b\nb 10 x\na 2 y\nc 2 a\n  d 1.5 q\nB -3 z\n", 0, t, S, "-k2,2nr");
    EXPECT_OUT("B -3 z\n  d 1.5 q\na 2 y\nc 2 a\nb 10 x\na 10 b\n", 0, t, S, "-s", "-k2,2n");
    EXPECT_OUT("B -3 z\n  d 1.5 q\na 2 y\nb 10 x\n", 0, t, S, "-u", "-k2,2n");
    EXPECT_OUT("c 2 a\na 10 b\n  d 1.5 q\nb 10 x\na 2 y\nB -3 z\n", 0, t, S, "-k3");
    EXPECT_OUT("B -3 z\na 10 b\na 2 y\nb 10 x\nc 2 a\n  d 1.5 q\n", 0, t, S, "-b", "-k1,1");
    EXPECT_OUT("a 2 y\na 10 b\nB -3 z\nb 10 x\nc 2 a\n  d 1.5 q\n", 0, t, S, "-bf", "-k1,1", "-k2,2n");
    EXPECT_OUT("a:2\nb:10\nc:1\n", 0, "c:1\nb:10\na:2\n", S, "-t:", "-k1,1");
    EXPECT_OUT("c:1\na:2\nb:10\n", 0, "c:1\nb:10\na:2\n", S, "-t:", "-k2n");
    EXPECT_OUT("x:b:2\ny:a:2\nz:a:1\n", 0, "z:a:1\ny:a:2\nx:b:2\n", S, "-t:", "-k3,3nr", "-k1,1");
    EXPECT_OUT("ab1\nba2\naa3\n", 0, "aa3\nab1\nba2\n", S, "-k1.3");
    EXPECT_OUT("-10\n-2\n0\n0.5\n3\n10\n", 0, "10\n-2\n3\n0.5\n-10\n0\n", S, "-n");
    EXPECT_OUT("abc\n-2.5\n5\n1e3\n", 0, "1e3\n5\n-2.5\nabc\n", S, "-g");
    EXPECT_OUT("500\n10K\n2M\n1G\n", 0, "10K\n2M\n500\n1G\n", S, "-h");
    EXPECT_OUT("xx\njan\nFeb\nDEC\n", 0, "Feb\njan\nDEC\nxx\n", S, "-M");
    EXPECT_OUT("a\nb\nc\n", 0, "c\nb\na\nb\nc\n", S, "-u");
    EXPECT_OUT("a!b\nab\n", 0, "ab\na!b\n", S);
    EXPECT_OUT("a!b\nab\n", 0, "a!b\nab\n", S, "-d", "-s");
    EXPECT_OUT("ab\na!b\n", 0, "ab\na!b\n", S, "-d", "-s");
    EXPECT_OUT("", 0, "1\n2\n2\n", S, "-c");
    EXPECT_OUT("", 1, "1\n3\n2\n", S, "-c");
    EXPECT_OUT("", 1, "1\n2\n2\n", S, "-cu");
    EXPECT_OUT("", 1, "1\n3\n2\n", S, "-C");
    EXPECT_OUT("", 0, "", S);
    EXPECT_OUT("x\n", 0, "x", S);
    EXPECT_OUT(NULL, 2, NULL, S, "-k0");
    EXPECT_OUT(NULL, 2, NULL, S, "/no/such/file");
    /* merge and -o (the output may be an input) */
    prog_write_file("/tmp/so1.txt", "a\nc\ne\n");
    prog_write_file("/tmp/so2.txt", "b\nd\n");
    EXPECT_OUT("a\nb\nc\nd\ne\n", 0, NULL, S, "-m", "/tmp/so1.txt", "/tmp/so2.txt");
    EXPECT_OUT("", 0, NULL, S, "-r", "-o", "/tmp/so1.txt", "/tmp/so1.txt");
    EXPECT_FILE("/tmp/so1.txt", "e\nc\na\n");
    unlink("/tmp/so1.txt");
    unlink("/tmp/so2.txt");
    /* larger input: 2000 numbers in reverse */
    {
        char *in = malloc(20000), *want = malloc(20000);
        size_t a = 0, b = 0;

        for (int i = 2000; i >= 1; i--)
            a += (size_t) sprintf(in + a, "%d\n", i);
        for (int i = 1; i <= 2000; i++)
            b += (size_t) sprintf(want + b, "%d\n", i);
        EXPECT_OUT(want, 0, in, S, "-n");
        free(in);
        free(want);
    }
    return prog_done("sort");
}
