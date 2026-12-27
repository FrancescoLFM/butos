/* find: predicates, operators, -prune, depth limits, actions */
#include "tt.h"

#define F BIN "find"
#define T "/tmp/ft"

int main(void)
{
    mkdir(T, 0755);
    mkdir(T "/a", 0755);
    mkdir(T "/a/b", 0755);
    mkdir(T "/c", 0755);
    mkdir(T "/e", 0755);
    prog_write_file(T "/a/x.txt", "hello");
    prog_write_file(T "/a/b/y.TXT", "");
    {
        char big[2000];

        memset(big, 'z', sizeof(big));
        big[sizeof(big) - 1] = '\0';
        prog_write_file(T "/c/big", big);
    }

    EXPECT_SORTED(T "\n" T "/a\n" T "/a/b\n" T "/a/b/y.TXT\n" T "/a/x.txt\n" T "/c\n" T "/c/big\n" T "/e\n", 0, NULL,
                  F, T);
    EXPECT_SORTED(T "/a/x.txt\n", 0, NULL, F, T, "-name", "*.txt");
    EXPECT_SORTED(T "/a/b/y.TXT\n" T "/a/x.txt\n", 0, NULL, F, T, "-iname", "*.txt");
    EXPECT_SORTED(T "\n" T "/a\n" T "/a/b\n" T "/c\n" T "/e\n", 0, NULL, F, T, "-type", "d");
    EXPECT_SORTED(T "/a/b/y.TXT\n" T "/a/x.txt\n" T "/c/big\n", 0, NULL, F, T, "-type", "f");
    EXPECT_SORTED(T "/c/big\n", 0, NULL, F, T, "-type", "f", "-size", "+1");
    EXPECT_SORTED(T "/c/big\n", 0, NULL, F, T, "-size", "1999c");
    EXPECT_SORTED(T "/a/b/y.TXT\n" T "/a/x.txt\n", 0, NULL, F, T, "-type", "f", "-size", "-2");
    EXPECT_SORTED(T "/a/b/y.TXT\n" T "/e\n", 0, NULL, F, T, "-empty");
    EXPECT_SORTED(T "\n" T "/a\n" T "/c\n" T "/e\n", 0, NULL, F, T, "-maxdepth", "1");
    EXPECT_SORTED(T "/a/b/y.TXT\n" T "/a/x.txt\n" T "/c/big\n", 0, NULL, F, T, "-mindepth", "2", "-type", "f");
    EXPECT_SORTED(T "/a/b\n" T "/a/b/y.TXT\n", 0, NULL, F, T, "-path", "*a/b*");
    EXPECT_SORTED(T "\n" T "/c\n" T "/c/big\n" T "/e\n", 0, NULL, F, T, "-name", "a", "-prune", "-o", "-print");
    EXPECT_SORTED(T "/a/b/y.TXT\n" T "/a/x.txt\n" T "/c/big\n", 0, NULL, F, T, "!", "-type", "d");
    EXPECT_SORTED(T "/a/b/y.TXT\n" T "/a/x.txt\n" T "/c/big\n", 0, NULL, F, T, "-not", "-type", "d");
    EXPECT_SORTED(T "/a/x.txt\n" T "/c/big\n", 0, NULL, F, T, "(", "-name", "x.txt", "-o", "-name", "big", ")",
                  "-print");
    EXPECT_SORTED(T "/a/x.txt\n", 0, NULL, F, T, "-type", "f", "-a", "-name", "x*");
    EXPECT_SORTED(T "/c/big\n", 0, NULL, F, T, "-mtime", "-1", "-name", "big");
    EXPECT_SORTED("", 0, NULL, F, T, "-mtime", "+1");
    EXPECT_SORTED(T "/a/x.txt\n", 0, NULL, F, T "/a/x.txt");
    EXPECT_SORTED("[" T "/a/b/y.TXT]\n[" T "/a/x.txt]\n[" T "/c/big]\n", 0, NULL, F, T, "-type", "f", "-exec",
                  "bin/args", "{}", ";");
    EXPECT_SORTED("[x:" T "/c/big]\n", 0, NULL, F, T, "-name", "big", "-exec", "bin/args", "x:{}", ";");
    EXPECT_OUT("[" T "/c/big]\n", 0, NULL, F, T "/c", "-type", "f", "-exec", "bin/args", "{}", "+");
    EXPECT_SORTED(T "/a/b/y.TXT:0\n" T "/a/x.txt:1\n", 0, NULL, F, T "/a", "-type", "f", "-exec", BIN "grep", "-c",
                  "", "{}", "+");
    EXPECT_OUT(T "/c/big", 0, NULL, F, T "/c", "-name", "big", "-print0");
    EXPECT_OUT(T "/c\n", 0, NULL, F, T "/c", "-print", "-quit");
    EXPECT_SORTED(T "/c\n" T "/c/big\n", 0, NULL, F, T "/c", "-depth");
    EXPECT_OUT(NULL, 1, NULL, F, "/no/such/dir");
    EXPECT_OUT(NULL, 1, NULL, F, T, "-bogus");
    /* -delete removes the tree bottom up */
    EXPECT_OUT("", 0, NULL, F, T "/a", "-delete");
    EXPECT_SORTED(T "\n" T "/c\n" T "/c/big\n" T "/e\n", 0, NULL, F, T);
    EXPECT_OUT("", 0, NULL, F, T, "-delete");
    EXPECT_OUT(NULL, 1, NULL, F, T);
    return prog_done("find");
}
