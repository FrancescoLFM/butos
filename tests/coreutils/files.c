/* cat, wc, head, tail, tee on small fixtures */

#include "cut.h"

#define D "/tmp/cuf"
#define A D "/a.txt"
#define BF D "/b.txt"
#define E D "/e.txt"
#define N D "/n.txt"
#define BIN D "/bin.dat"

static void setup(void)
{
    char buf[256], lines[128] = "";

    fixture_dir(D);
    prog_write_file(A, "one\ntwo\nthree\n");
    prog_write_file(BF, "x\ny");
    prog_write_file(E, "");
    for (int i = 1; i <= 20; i++)
        sprintf(lines + strlen(lines), "%d\n", i);
    prog_write_file(N, lines);
    for (int i = 0; i < 256; i++)
        buf[i] = (char) i;
    write_bytes(BIN, buf, sizeof buf);
}

static void cat(void)
{
    OUT("one\ntwo\nthree\n", 0, NULL, B("cat"), A);
    OUT("one\ntwo\nthree\nx\ny", 0, NULL, B("cat"), A, BF);
    OUT("", 0, NULL, B("cat"), E);
    OUT("in\n", 0, "in\n", B("cat"));
    OUT("in\n", 0, "in\n", B("cat"), "-");
    OUT("x\nymid\none\ntwo\nthree\n", 0, "mid\n", B("cat"), BF, "-", A);
    OUT("     1\tone\n     2\ttwo\n     3\tthree\n", 0, NULL, B("cat"), "-n", A);
    OUT("     1\ta\n     2\t\n     3\tb\n", 0, "a\n\nb\n", B("cat"), "-n");
    OUT("     1\ta\n\n     2\tb\n", 0, "a\n\nb\n", B("cat"), "-b");
    OUT("a\n\nb\n\n", 0, "a\n\n\n\nb\n\n\n", B("cat"), "-s");
    OUT("a\tb$\n$\n", 0, "a\tb\n\n", B("cat"), "-E");
    OUT("a^Ib\n", 0, "a\tb\n", B("cat"), "-T");
    OUT("^A^?M-C\n", 0, "\001\177\303\n", B("cat"), "-v");
    OUT("^A^I$\n", 0, "\001\t\n", B("cat"), "-A");
    /* Line numbers continue across files */
    OUT("     1\tx\n     2\tyone\n     3\ttwo\n     4\tthree\n", 0, NULL, B("cat"), "-n", BF, A);
    ERR("cat: " D "/nope: No such file or directory", 1, NULL, B("cat"), D "/nope");
    OUT("one\ntwo\nthree\n", 1, NULL, B("cat"), A, D "/nope");
    ERR("usage", 1, NULL, B("cat"), "-z");
    ERR("cat: " D ": Is a directory", 1, NULL, B("cat"), D);
    CHECK(REDIR(BIN, D "/out.dat", B("cat")) == 0 && same_files(BIN, D "/out.dat"), "cat binary through stdin");
    CHECK(REDIR(NULL, D "/out.dat", B("cat"), BIN, E) == 0 && same_files(BIN, D "/out.dat"), "cat binary file");
}

static void wc(void)
{
    OUT(" 3  3 14 " A "\n", 0, NULL, B("wc"), A);
    OUT("3 " A "\n", 0, NULL, B("wc"), "-l", A);
    OUT("2 " BF "\n", 0, NULL, B("wc"), "-w", BF);
    OUT("0 " E "\n", 0, NULL, B("wc"), "-c", E);
    OUT(" 1  2 12\n", 0, "hello world\n", B("wc"));
    OUT("3\n", 0, "a\nb\nc\n", B("wc"), "-l");
    OUT("0\n", 0, "no newline", B("wc"), "-l");
    OUT("3 " A "\n1 " BF "\n4 total\n", 0, NULL, B("wc"), "-l", A, BF);
    OUT("2\n", 0, "\303\251\n", B("wc"), "-m");
    OUT("3\n", 0, "\303\251\n", B("wc"), "-c");
    OUT("1 3\n", 0, "  a  b\tc\n", B("wc"), "-lw");
    OUT("3 " A "\n3 total\n", 1, NULL, B("wc"), "-l", A, D "/nope");
    ERR("No such file", 1, NULL, B("wc"), D "/nope");
    ERR("usage", 1, NULL, B("wc"), "-x");
    {
        char *out = RUN(NULL, NULL, B("wc"), "-c", BIN);
        CHECK(out && strcmp(out, "256 " BIN "\n") == 0, "wc -c binary: %s", out);
        free(out);
    }
}

static void head(void)
{
    OUT("1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n", 0, NULL, B("head"), N);
    OUT("1\n2\n3\n", 0, NULL, B("head"), "-n", "3", N);
    OUT("1\n2\n3\n", 0, NULL, B("head"), "-n3", N);
    OUT("1\n2\n3\n", 0, NULL, B("head"), "-3", N);
    OUT("1\n2\n3", 0, NULL, B("head"), "-c", "5", N);
    OUT("1\n2\n3\n", 0, NULL, B("head"), "-n", "-17", N);
    OUT("1\n2\n3", 0, NULL, B("head"), "-c", "-46", N);
    OUT("", 0, NULL, B("head"), "-n", "0", N);
    OUT("x\ny", 0, NULL, B("head"), BF);
    OUT("x\n", 0, NULL, B("head"), "-n", "-1", BF);
    OUT("a\nb\n", 0, "a\nb\nc\n", B("head"), "-n", "2");
    OUT("a\n", 0, "a\nb\nc\n", B("head"), "-n", "-2", "-");
    OUT("==> " A " <==\none\ntwo\n\n==> " BF " <==\nx\ny", 0, NULL, B("head"), "-n", "2", A, BF);
    OUT("one\nx\n", 0, NULL, B("head"), "-q", "-n", "1", A, BF);
    OUT("==> " A " <==\none\n", 0, NULL, B("head"), "-v", "-n", "1", A);
    OUT("==> standard input <==\nq\n", 0, "q\n", B("head"), "-v", "-n", "1");
    ERR("invalid number of lines", 1, NULL, B("head"), "-n", "abc", N);
    ERR("No such file", 1, NULL, B("head"), D "/nope");
    ERR("usage", 1, NULL, B("head"), "-z");
}

static void tail(void)
{
    OUT("11\n12\n13\n14\n15\n16\n17\n18\n19\n20\n", 0, NULL, B("tail"), N);
    OUT("18\n19\n20\n", 0, NULL, B("tail"), "-n", "3", N);
    OUT("18\n19\n20\n", 0, NULL, B("tail"), "-3", N);
    OUT("18\n19\n20\n", 0, NULL, B("tail"), "-n", "+18", N);
    OUT("18\n19\n20\n", 0, NULL, B("tail"), "+18", N);
    OUT("20\n", 0, NULL, B("tail"), "-c", "3", N);
    OUT("0\n", 0, NULL, B("tail"), "-c", "+50", N);
    OUT("y", 0, NULL, B("tail"), "-n", "1", BF);
    OUT("x\ny", 0, NULL, B("tail"), BF);
    OUT("", 0, NULL, B("tail"), "-n", "0", N);
    OUT("", 0, NULL, B("tail"), E);
    OUT("b\nc\n", 0, "a\nb\nc\n", B("tail"), "-n", "2");
    OUT("c", 0, "a\nb\nc", B("tail"), "-n", "1");
    OUT("b\nc\n", 0, "a\nb\nc\n", B("tail"), "-n", "+2", "-");
    OUT("c\n", 0, "a\nb\nc\n", B("tail"), "-c", "2");
    OUT("one\ntwo\nthree\n", 0, NULL, B("tail"), "-n", "100", A);
    OUT("==> " A " <==\nthree\n\n==> " BF " <==\ny", 0, NULL, B("tail"), "-n", "1", A, BF);
    ERR("invalid number of lines", 1, NULL, B("tail"), "-n", "x", N);
    ERR("No such file", 1, NULL, B("tail"), D "/nope");
    ERR("usage", 1, NULL, B("tail"), "-z");
}

static void tee(void)
{
    OUT("data\n", 0, "data\n", B("tee"), D "/t1", D "/t2");
    CHECK(file_is(D "/t1", "data\n") && file_is(D "/t2", "data\n"), "tee files");
    OUT("more\n", 0, "more\n", B("tee"), "-a", D "/t1");
    CHECK(file_is(D "/t1", "data\nmore\n"), "tee -a");
    OUT("new\n", 0, "new\n", B("tee"), D "/t1");
    CHECK(file_is(D "/t1", "new\n"), "tee truncates");
    OUT("x\n", 0, "x\n", B("tee"));
    OUT("", 0, "", B("tee"), "-i", D "/t3");
    CHECK(file_is(D "/t3", ""), "tee empty input creates the file");
    ERR("No such file", 1, "x\n", B("tee"), "/nonexist/dir/f");
    OUT("x\n", 1, "x\n", B("tee"), "/nonexist/dir/f", D "/t4");
    CHECK(file_is(D "/t4", "x\n"), "tee continues after a bad file");
    ERR("usage", 1, NULL, B("tee"), "-z");
}

int main(void)
{
    setup();
    cat();
    wc();
    head();
    tail();
    tee();
    remove_tree(D);
    return prog_done("files");
}
