/* sed: addresses, commands, classic one-liners, -i, w files */
#include "tt.h"

#define S BIN "sed"

int main(void)
{
    const char *five = "one\ntwo\nthree\nfour\nfive\n";

    /* printing and addresses */
    EXPECT_OUT("two\nthree\n", 0, five, S, "-n", "2,3p");
    EXPECT_OUT("five\n", 0, five, S, "-n", "$p");
    EXPECT_OUT("5\n", 0, five, S, "-n", "$=");
    EXPECT_OUT("two\nthree\nfour\n", 0, five, S, "-n", "/^t/,/^f/p");
    EXPECT_OUT("one\nfive\n", 0, five, S, "/two/,/four/d");
    EXPECT_OUT("one\nthree\nfive\n", 0, five, S, "n;d");
    EXPECT_OUT("one\nthree\nfive\n", 0, five, S, "-n", "1~2p");
    EXPECT_OUT("two\nthree\n", 0, five, S, "-n", "2,+1p");
    EXPECT_OUT("one\nfive\n", 0, five, S, "2,4!p;d");
    EXPECT_OUT("One\ntwo\n", 0, "one\ntwo\n", S, "0,/o/s/o/O/");
    EXPECT_OUT("One\ntwO\n", 0, "one\ntwo\n", S, "1,/o/s/o/O/");
    EXPECT_OUT("three\n", 0, five, S, "-n", "\\,hr,p");
    EXPECT_OUT("TWO\n", 0, five, S, "-n", "/TWO/Is/.*/TWO/p");
    /* s command */
    EXPECT_OUT("hexlo\n", 0, "hello\n", S, "s/l/x/");
    EXPECT_OUT("hexxo\n", 0, "hello\n", S, "s/l/x/g");
    EXPECT_OUT("helxo\n", 0, "hello\n", S, "s/l/x/2");
    EXPECT_OUT("-a-b-c-\n", 0, "abc\n", S, "s/x*/-/g");
    EXPECT_OUT("xbxcx\n", 0, "baaac\n", S, "s/a*/x/g");
    EXPECT_OUT("world hello\n", 0, "hello world\n", S, "s/\\(.*\\) \\(.*\\)/\\2 \\1/");
    EXPECT_OUT("world hello\n", 0, "hello world\n", S, "-E", "s/(.*) (.*)/\\2 \\1/");
    EXPECT_OUT("[hello]\n", 0, "hello\n", S, "s/.*/[&]/");
    EXPECT_OUT("a&b\n", 0, "ab\n", S, "s/a/a\\&/");
    EXPECT_OUT("/usr/local\n", 0, "/usr/bin\n", S, "s|/bin|/local|");
    EXPECT_OUT("a\nb\n", 0, "a b\n", S, "s/ /\\n/");
    EXPECT_OUT("a\nb\n", 0, "a b\n", S, "s/ /\\\n/");
    EXPECT_OUT("HeLL!o\n", 0, "hello\n", S, "s/\\(.\\)/\\u\\1/;s/l\\+/\\U&\\E!/");
    EXPECT_OUT("x\nx\n", 0, "a\n", S, "s/a/x/p");
    EXPECT_OUT("aXc\n", 0, "abc\n", S, "s/B/X/I");
    EXPECT_OUT("yes\n", 0, "a\n", S, "s/a/b/;ta;s/.*/no/;b;:a;s/.*/yes/");
    EXPECT_OUT("no\n", 0, "a\n", S, "s/x/b/;ta;s/.*/no/;b;:a;s/.*/yes/");
    /* classic one-liners */
    EXPECT_OUT("five\nfour\nthree\ntwo\none\n", 0, five, S, "1!G;h;$!d");
    EXPECT_OUT("1\none\n2\ntwo\n", 0, "one\ntwo\n", S, "=");
    EXPECT_OUT("one two three four five\n", 0, five, S, ":a;N;$!ba;s/\\n/ /g");
    EXPECT_OUT("one two\nthree four\nfive\n", 0, five, S, "$!N;s/\\n/ /");
    EXPECT_OUT("four\nfive\n", 0, five, S, "$!N;$!D");
    EXPECT_OUT("five\n", 0, five, S, "$!d");
    EXPECT_OUT("eno\n", 0, "one\n", S, "/\\n/!G;s/\\(.\\)\\(.*\\n\\)/&\\2\\1/;//D;s/.//");
    EXPECT_OUT("a\nb\n", 0, "a\n\n\nb\n", S, "/^$/d");
    EXPECT_OUT("  x\n", 0, "x\n", S, "s/^/  /");
    EXPECT_OUT("x\n", 0, "  x  \n", S, "s/^[ \t]*//;s/[ \t]*$//");
    /* text commands */
    EXPECT_OUT("one\nnew\ntwo\n", 0, "one\ntwo\n", S, "1a\\\nnew");
    EXPECT_OUT("one\nnew\ntwo\n", 0, "one\ntwo\n", S, "1a new");
    EXPECT_OUT("new\none\ntwo\n", 0, "one\ntwo\n", S, "1i\\\nnew");
    EXPECT_OUT("CH\n", 0, "one\ntwo\n", S, "1,2c\\\nCH");
    EXPECT_OUT("CH\nCH\n", 0, "one\ntwo\n", S, "c CH");
    EXPECT_OUT("l1\nl2\nx\n", 0, "x\n", S, "1i\\\nl1\\\nl2");
    EXPECT_OUT("a\\tb\\\\$\n", 0, "a\tb\\\n", S, "-n", "l");
    EXPECT_OUT("ABC\n", 0, "abc\n", S, "y/abc/ABC/");
    EXPECT_OUT("a b\n", 0, "a\tb\n", S, "y/\\t/ /");
    EXPECT_OUT("one\n", 0, five, S, "q");
    EXPECT_OUT("one\n", 5, five, S, "q5");
    EXPECT_OUT("", 0, five, S, "Q");
    EXPECT_OUT("one\ntwo\n", 0, five, S, "2q");
    EXPECT_OUT("\nb\n", 0, "b\n", S, "x;G");
    EXPECT_OUT("one\n", 0, "one\n", S, "-n", "h;x;p");
    EXPECT_OUT("x\nx\n", 0, "x\n", S, "-n", "p;p");
    EXPECT_OUT("x\n", 0, "x\n", S, "-n", "/x/{p;}");
    EXPECT_OUT("b\n", 0, "a\nb\n", S, "-n", "/b/{\n# comment\np\n}");
    EXPECT_OUT("a\n", 0, "a\nb\n", S, "#n\n1p");
    EXPECT_OUT("x\nx", 0, "x", S, "p");
    EXPECT_OUT("a\nb\n", 0, "x\n", S, "-n", "-e", "$!d", "-e", "s/.*/a\\nb/p", "/dev/null", "-");
    EXPECT_OUT(NULL, 1, "x\n", S, "k");
    EXPECT_OUT(NULL, 1, "x\n", S, "s/a/b");
    EXPECT_OUT(NULL, 1, "x\n", S, "b nolabel");
    /* several files: one stream, or separate with -s */
    prog_write_file("/tmp/sa.txt", "1\n2\n");
    prog_write_file("/tmp/sb.txt", "3\n4\n");
    EXPECT_OUT("4\n", 0, NULL, S, "-n", "$p", "/tmp/sa.txt", "/tmp/sb.txt");
    EXPECT_OUT("2\n4\n", 0, NULL, S, "-s", "-n", "$p", "/tmp/sa.txt", "/tmp/sb.txt");
    EXPECT_OUT("1\n2\n3\n4\n", 0, NULL, S, "", "/tmp/sa.txt", "/tmp/sb.txt");
    /* -f script, r and w files */
    prog_write_file("/tmp/sscr.sed", "s/1/one/\n/2/w /tmp/sw.txt\n$r /tmp/sb.txt\n");
    EXPECT_OUT("one\n2\n3\n4\n", 0, NULL, S, "-f", "/tmp/sscr.sed", "/tmp/sa.txt");
    EXPECT_FILE("/tmp/sw.txt", "2\n");
    /* in place, with and without backup suffix */
    EXPECT_OUT("", 0, NULL, S, "-i", "s/1/X/", "/tmp/sa.txt");
    EXPECT_FILE("/tmp/sa.txt", "X\n2\n");
    EXPECT_OUT("", 0, NULL, S, "-i.bak", "1d", "/tmp/sa.txt", "/tmp/sb.txt");
    EXPECT_FILE("/tmp/sa.txt", "2\n");
    EXPECT_FILE("/tmp/sb.txt", "4\n");
    EXPECT_FILE("/tmp/sa.txt.bak", "X\n2\n");
    EXPECT_FILE("/tmp/sb.txt.bak", "3\n4\n");
    unlink("/tmp/sa.txt");
    unlink("/tmp/sb.txt");
    unlink("/tmp/sa.txt.bak");
    unlink("/tmp/sb.txt.bak");
    unlink("/tmp/sscr.sed");
    unlink("/tmp/sw.txt");
    return prog_done("sed");
}
