/* cut: bytes, characters, fields, ranges, -s, -d, --complement */
#include "tt.h"

#define C BIN "cut"

int main(void)
{
    const char *in = "a:b:c:d\nxyz\n1:2\n";

    EXPECT_OUT("b\nxyz\n2\n", 0, in, C, "-d:", "-f2");
    EXPECT_OUT("a:c:d\nxyz\n1\n", 0, in, C, "-d", ":", "-f1,3-");
    EXPECT_OUT("a:b\n1:2\n", 0, in, C, "-d:", "-f-2", "-s");
    EXPECT_OUT("a:c\nxyz\n1\n", 0, in, C, "-d:", "-f3,1");
    EXPECT_OUT(":b\nyz\n:2\n", 0, in, C, "-c2-3");
    EXPECT_OUT("ab\nxz\n12\n", 0, in, C, "-b1,3");
    EXPECT_OUT(NULL, 1, in, C, "-b1", "-c1");
    EXPECT_OUT("b:c:d\nz\n2\n", 0, in, C, "-c3-");
    EXPECT_OUT("bcd\n", 0, "abcd\n", C, "-c", "2 3 4");
    EXPECT_OUT("2\t3\n", 0, "1\t2\t3\n", C, "-f2-");
    EXPECT_OUT("a\n", 0, "abc\n", C, "--complement", "-c2-");
    EXPECT_OUT("a-c\n", 0, "a:b:c\n", C, "-d:", "-f1,3", "--output-delimiter=-");
    EXPECT_OUT(NULL, 1, in, C, "-f0");
    EXPECT_OUT(NULL, 1, in, C, "-c3-2");
    EXPECT_OUT(NULL, 1, in, C, "-d::", "-f1");
    EXPECT_OUT(NULL, 1, in, C);
    return prog_done("cut");
}
