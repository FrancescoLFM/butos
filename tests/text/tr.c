/* tr: translation, ranges, classes, repeats, -d -s -c */
#include "tt.h"

#define T BIN "tr"

int main(void)
{
    const char *in = "Hello,   World 123\n";

    EXPECT_OUT("HELLO,   WORLD 123\n", 0, in, T, "a-z", "A-Z");
    EXPECT_OUT("HELLO,   WORLD 123\n", 0, in, T, "[:lower:]", "[:upper:]");
    EXPECT_OUT("hello,   world 123\n", 0, in, T, "[:upper:]", "[:lower:]");
    EXPECT_OUT("Hello,   World \n", 0, in, T, "-d", "[:digit:]");
    EXPECT_OUT("Hello, World 123\n", 0, in, T, "-s", " ");
    EXPECT_OUT("HelloWorld", 0, in, T, "-cd", "[:alpha:]");
    EXPECT_OUT("HelloWorld\n", 0, in, T, "-cd", "[:alpha:]\\n");
    EXPECT_OUT("Hello\nWorld\n123\n", 0, in, T, "-cs", "[:alnum:]", "[\\n*]");
    EXPECT_OUT("He000,   W0r0d 123\n", 0, in, T, "lo", "0");
    EXPECT_OUT("Uryyb,   Jbeyq 123\n", 0, in, T, "a-zA-Z", "n-za-mN-ZA-M");
    EXPECT_OUT("Heo, Word 123\n", 0, in, T, "-ds", "l", " ");
    EXPECT_OUT("a b\n", 0, "a\tb\n", T, "\\t", " ");
    EXPECT_OUT("aXc\n", 0, "abc\n", T, "\\142", "X");
    EXPECT_OUT("xxxd\n", 0, "abcd\n", T, "abc", "[x*]");
    EXPECT_OUT("xyyd\n", 0, "abcd\n", T, "abc", "x[y*2]");
    EXPECT_OUT("a-b-", 0, "a b\n", T, "[:space:]", "-");
    EXPECT_OUT("aaa\n", 0, "a=b\n", T, "[=b=]=", "a");
    EXPECT_OUT(NULL, 1, in, T, "z-a", "x");
    EXPECT_OUT(NULL, 1, in, T, "a");
    EXPECT_OUT(NULL, 1, in, T, "[:foo:]", "x");
    return prog_done("tr");
}
