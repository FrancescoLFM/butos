/* grep, egrep, fgrep: regex flavours, options, exit status, -r */
#include "tt.h"

#define G BIN "grep"
#define F "data/fruit.txt"

int main(void)
{
    const char *in = "apple pie\nbanana split\nCherry tart\napple\ngrape fruit\n\nfoo123 bar\nthe the end\n";

    /* basic matching and exit status */
    EXPECT_OUT("apple pie\napple\n", 0, in, G, "apple");
    EXPECT_OUT("", 1, in, G, "kiwi");
    EXPECT_OUT(NULL, 2, NULL, G, "x", "/no/such/file");
    EXPECT_OUT("", 2, NULL, G, "-s", "x", "/no/such/file");
    EXPECT_OUT(NULL, 2, NULL, G, "a\\(");
    /* BRE: anchors, classes, intervals, backreferences, GNU \+ \| */
    EXPECT_OUT("apple pie\napple\n", 0, in, G, "^ap");
    EXPECT_OUT("apple\n", 0, in, G, "^apple$");
    EXPECT_OUT("\n", 0, in, G, "^$");
    EXPECT_OUT("foo123 bar\n", 0, in, G, "[[:digit:]]\\{3\\}");
    EXPECT_OUT("the the end\n", 0, in, G, "\\(the\\) \\1");
    EXPECT_OUT("apple pie\napple\ngrape fruit\n", 0, in, G, "p\\+le\\|ruit");
    EXPECT_OUT("banana split\n", 0, in, G, "\\(an\\)\\{2\\}");
    EXPECT_OUT("Cherry tart\n", 0, in, G, "[A-Z]");
    EXPECT_OUT("foo123 bar\n", 0, in, G, "o*1");
    /* ERE */
    EXPECT_OUT("apple pie\napple\ngrape fruit\n", 0, in, G, "-E", "p+le|ruit");
    EXPECT_OUT("banana split\n", 0, in, G, "-E", "(an){2}a");
    EXPECT_OUT("the the end\n", 0, in, G, "-E", "(the) \\1");
    EXPECT_OUT("foo123 bar\n", 0, in, BIN "egrep", "[0-9]+ b");
    EXPECT_OUT("", 1, in, G, "-E", "^a.?$");
    /* fixed strings */
    EXPECT_OUT("", 1, in, G, "-F", "a.p");
    EXPECT_OUT("x.y\n", 0, "x.y\nxzy\n", G, "-F", "x.y");
    EXPECT_OUT("x.y\n", 0, "x.y\nxzy\n", BIN "fgrep", ".");
    EXPECT_OUT("Cherry tart\n", 0, in, G, "-Fi", "cherry");
    /* options */
    EXPECT_OUT("Cherry tart\n", 0, in, G, "-i", "CHERRY");
    EXPECT_OUT("2\n", 0, in, G, "-c", "apple");
    EXPECT_OUT("6\n", 0, in, G, "-vc", "apple");
    EXPECT_OUT("1:apple pie\n4:apple\n", 0, in, G, "-n", "apple");
    EXPECT_OUT("apple\n", 0, in, G, "-x", "apple");
    EXPECT_OUT("apple\n", 0, in, G, "-xF", "apple");
    EXPECT_OUT("the the end\n", 0, in, G, "-w", "the");
    EXPECT_OUT("", 1, "thereby\nbathe\n", G, "-w", "the");
    EXPECT_OUT("foo-bar\n", 0, "foo-bar\nfoobar\n", G, "-w", "bar");
    EXPECT_OUT("the\nthe\n", 0, in, G, "-o", "the");
    EXPECT_OUT("123\n", 0, in, G, "-oE", "[0-9]+");
    EXPECT_OUT("7:123\n", 0, in, G, "-noE", "[0-9]+");
    EXPECT_OUT("", 0, in, G, "-q", "apple");
    EXPECT_OUT("", 1, in, G, "-q", "kiwi");
    EXPECT_OUT("apple pie\nCherry tart\napple\n", 0, in, G, "-e", "apple", "-e", "Ch");
    EXPECT_OUT("apple pie\napple\n", 0, in, G, "-f", "data/pats.txt");
    EXPECT_OUT("apple pie\nCherry tart\napple\n", 0, in, G, "-i", "-f", "data/pats.txt");
    EXPECT_OUT("apple pie\nCherry tart\napple\n", 0, in, G, "apple\nCh");
    EXPECT_OUT("Cherry tart\n", 0, in, G, "-v", "-e", "a.*[ae]", "-e", "^$", "-e", "[0-9]", "-e", "the");
    /* file names */
    EXPECT_OUT("data/fruit.txt:apple\n", 0, NULL, G, "-H", "^apple$", F);
    EXPECT_OUT("data/fruit.txt\n", 0, NULL, G, "-l", "apple", F, "/dev/null");
    EXPECT_OUT("/dev/null\n", 0, NULL, G, "-L", "apple", F, "/dev/null");
    EXPECT_OUT("data/fruit.txt:2\n/dev/null:0\n", 0, NULL, G, "-c", "apple", F, "/dev/null");
    EXPECT_OUT("apple\napple\n", 0, NULL, G, "-h", "^apple$", F, F);
    EXPECT_OUT("(standard input):apple\n", 0, "apple\n", G, "-H", "apple");
    /* context */
    EXPECT_OUT("banana split\nCherry tart\napple\n--\nfoo123 bar\nthe the end\n", 0, in, G, "-C1", "Cherry\\|end");
    EXPECT_OUT("2-banana split\n3:Cherry tart\n", 0, in, G, "-n", "-B1", "Cherry");
    /* color */
    EXPECT_OUT("a\033[01;31mpp\033[mle\n", 0, "apple\n", G, "--color=always", "pp");

    /* -r on a tree */
    mkdir("/tmp/gr", 0755);
    mkdir("/tmp/gr/sub", 0755);
    prog_write_file("/tmp/gr/one.txt", "needle\nhay\n");
    prog_write_file("/tmp/gr/sub/two.txt", "hay\nneedle in hay\n");
    EXPECT_OUT("/tmp/gr/sub/two.txt:2:needle in hay\n", 0, NULL, G, "-rn", "in hay", "/tmp/gr");
    EXPECT_OUT("/tmp/gr/one.txt\n/tmp/gr/sub/two.txt\n", 0, NULL, G, "-rl", "needle", "/tmp/gr/one.txt",
               "/tmp/gr/sub");
    EXPECT_OUT(NULL, 2, NULL, G, "needle", "/tmp/gr");
    unlink("/tmp/gr/sub/two.txt");
    unlink("/tmp/gr/one.txt");
    rmdir("/tmp/gr/sub");
    rmdir("/tmp/gr");
    return prog_done("grep");
}
