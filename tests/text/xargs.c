/* xargs: splitting and quoting, -n -L -I -0 -s -t -r -E, exit codes */
#include "tt.h"

#define X BIN "xargs"
#define A "bin/args"

int main(void)
{
    const char *in = "a b c\nd e\n f\n";

    EXPECT_OUT("[a] [b] [c] [d] [e] [f]\n", 0, in, X, A);
    EXPECT_OUT("[a] [b]\n[c] [d]\n[e] [f]\n", 0, in, X, "-n", "2", A);
    EXPECT_OUT("[a] [b] [c]\n[d] [e]\n[f]\n", 0, in, X, "-L", "1", A);
    EXPECT_OUT("[a] [b] [c] [d] [e]\n[f]\n", 0, in, X, "-L", "2", A);
    EXPECT_OUT("[x] [a] [b] [c] [d]\n", 0, "a b \nc\nd\n", X, "-L", "2", A, "x");
    EXPECT_OUT("[<one>] [one]\n[<two words>] [two words]\n", 0, "one\n  two words\n", X, "-I", "{}", A, "<{}>",
               "{}");
    WRITE_BIN("/tmp/xa0.bin", "a\0b c\0");
    EXPECT_OUT("[a]\n[b c]\n", 0, NULL, X, "-0", "-n1", "-a", "/tmp/xa0.bin", A);
    unlink("/tmp/xa0.bin");
    EXPECT_OUT("[x y]\n[z w]\n[q r]\n[]\n", 0, "\"x y\" z\\ w 'q r' ''", X, "-n1", A);
    EXPECT_OUT("\n", 0, "", X, A);
    EXPECT_OUT("", 0, "", X, "-r", A);
    EXPECT_OUT("[a] [b]\n", 0, "a b STOP c\n", X, "-E", "STOP", A);
    EXPECT_OUT("[a] [b] [c]\n[d] [e] [f]\n[g] [h]\n", 0, "a b c d e f g h\n", X, "-s", "16", A);
    EXPECT_OUT("[hi] [x]\n", 0, "x\n", X, "-t", A, "hi");
    EXPECT_OUT(NULL, 123, "1\n", X, BIN "grep", "-q", "nomatch");
    EXPECT_OUT(NULL, 127, "1\n", X, "/no/such/prog");
    EXPECT_OUT(NULL, 1, "'unterminated\n", X, A);
    if (access("/bin/echo", X_OK) == 0)
        EXPECT_OUT("a b c d e f\n", 0, in, X);
    /* batching with -P (results may interleave: sort them) */
    EXPECT_SORTED("[1] [2]\n[3] [4]\n[5]\n", 0, "1 2 3 4 5\n", X, "-n", "2", "-P", "3", A);
    return prog_done("xargs");
}
