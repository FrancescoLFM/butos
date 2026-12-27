/* expr: arithmetic, comparisons, | &, : matching, keywords, errors */
#include "tt.h"

#define E BIN "expr"

int main(void)
{
    EXPECT_OUT("3\n", 0, NULL, E, "1", "+", "2");
    EXPECT_OUT("4\n", 0, NULL, E, "10", "-", "3", "*", "2");
    EXPECT_OUT("14\n", 0, NULL, E, "(", "10", "-", "3", ")", "*", "2");
    EXPECT_OUT("3\n", 0, NULL, E, "7", "/", "2");
    EXPECT_OUT("-3\n", 0, NULL, E, "-7", "/", "2");
    EXPECT_OUT("1\n", 0, NULL, E, "7", "%", "3");
    EXPECT_OUT("-1\n", 0, NULL, E, "-7", "%", "3");
    EXPECT_OUT("0\n", 1, NULL, E, "2", "-", "2");
    EXPECT_OUT("-4\n", 0, NULL, E, "--", "-5", "+", "1");
    EXPECT_OUT("1\n", 0, NULL, E, "2", "=", "2");
    EXPECT_OUT("1\n", 0, NULL, E, "02", "=", "2");
    EXPECT_OUT("0\n", 1, NULL, E, "a", "=", "b");
    EXPECT_OUT("1\n", 0, NULL, E, "2", "!=", "02x");
    EXPECT_OUT("1\n", 0, NULL, E, "10", ">", "9");
    EXPECT_OUT("0\n", 1, NULL, E, "10", "<", "9");
    EXPECT_OUT("1\n", 0, NULL, E, "abc", "<", "abd");
    EXPECT_OUT("1\n", 0, NULL, E, "10", "<", "9a");
    EXPECT_OUT("1\n", 0, NULL, E, "3", "<=", "3");
    EXPECT_OUT("1\n", 0, NULL, E, "3", ">=", "3");
    EXPECT_OUT("a\n", 0, NULL, E, "a", "|", "b");
    EXPECT_OUT("b\n", 0, NULL, E, "", "|", "b");
    EXPECT_OUT("b\n", 0, NULL, E, "0", "|", "b");
    EXPECT_OUT("0\n", 1, NULL, E, "0", "|", "");
    EXPECT_OUT("a\n", 0, NULL, E, "a", "&", "b");
    EXPECT_OUT("0\n", 1, NULL, E, "a", "&", "0");
    EXPECT_OUT("0\n", 1, NULL, E, "", "&", "b");
    EXPECT_OUT("1\n", 0, NULL, E, "1", "+", "2", "=", "3", "&", "4", ">", "3");
    EXPECT_OUT("4\n", 0, NULL, E, "abcd", ":", ".*");
    EXPECT_OUT("bc\n", 0, NULL, E, "abc", ":", "a\\(.*\\)");
    EXPECT_OUT("0\n", 1, NULL, E, "abc", ":", "b");
    EXPECT_OUT("\n", 1, NULL, E, "abc", ":", "x\\(.*\\)");
    EXPECT_OUT("3\n", 0, NULL, E, "abc", ":", "[a-c]*");
    EXPECT_OUT("file\n", 0, NULL, E, "file.txt", ":", "\\(.*\\)\\.txt");
    EXPECT_OUT("2\n", 0, NULL, E, "aaa", ":", "a\\{2\\}");
    EXPECT_OUT("3\n", 0, NULL, E, "length", "abc");
    EXPECT_OUT("bc\n", 0, NULL, E, "substr", "abcd", "2", "2");
    EXPECT_OUT("3\n", 0, NULL, E, "index", "abcd", "dc");
    EXPECT_OUT("2\n", 0, NULL, E, "match", "abc", "a.");
    EXPECT_OUT("length\n", 0, NULL, E, "+", "length");
    EXPECT_OUT("abc\n", 0, NULL, E, "abc");
    EXPECT_OUT(NULL, 2, NULL, E, "1", "/", "0");
    EXPECT_OUT(NULL, 2, NULL, E, "1", "%", "0");
    EXPECT_OUT(NULL, 2, NULL, E, "a", "+", "1");
    EXPECT_OUT(NULL, 2, NULL, E, "1", "+");
    EXPECT_OUT(NULL, 2, NULL, E, "(", "1");
    EXPECT_OUT(NULL, 2, NULL, E, "9223372036854775807", "+", "1");
    EXPECT_OUT(NULL, 2, NULL, E);
    return prog_done("expr");
}
