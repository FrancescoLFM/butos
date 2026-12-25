/* uniq: counts, -d -u -D -i -f -s -w, input/output operands */
#include "tt.h"

#define U BIN "uniq"

int main(void)
{
    const char *in = "a\na\nb\nB\nb\nc\nc\nc\n";

    EXPECT_OUT("a\nb\nB\nb\nc\n", 0, in, U);
    EXPECT_OUT("      2 a\n      1 b\n      1 B\n      1 b\n      3 c\n", 0, in, U, "-c");
    EXPECT_OUT("a\nc\n", 0, in, U, "-d");
    EXPECT_OUT("b\nB\nb\n", 0, in, U, "-u");
    EXPECT_OUT("a\nb\nc\n", 0, in, U, "-i");
    EXPECT_OUT("      2 a\n      3 b\n      3 c\n", 0, in, U, "-ic");
    EXPECT_OUT("a\na\nc\nc\nc\n", 0, in, U, "-D");
    EXPECT_OUT("x 1\ny 1\n", 0, "x 1\nx 1\ny 1\n", U);
    EXPECT_OUT("x 1\n", 0, "x 1\ny 1\nz 1\n", U, "-f", "1");
    EXPECT_OUT("ax\n", 0, "ax\nbx\ncx\n", U, "-s", "1");
    EXPECT_OUT("ab1\nac\n", 0, "ab1\nab2\nac\n", U, "-w", "2");
    EXPECT_OUT("", 0, "", U);
    EXPECT_OUT("x\n", 0, "x", U);
    prog_write_file("/tmp/uin.txt", "1\n1\n2\n");
    EXPECT_OUT("", 0, NULL, U, "/tmp/uin.txt", "/tmp/uout.txt");
    EXPECT_FILE("/tmp/uout.txt", "1\n2\n");
    unlink("/tmp/uin.txt");
    unlink("/tmp/uout.txt");
    EXPECT_OUT(NULL, 1, NULL, U, "/no/such/file");
    return prog_done("uniq");
}
