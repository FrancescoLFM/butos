/* rev, tac, fold, paste, comm, nl, expand, unexpand, split, cksum,
   md5sum, sha256sum */

#include "cut.h"

#define D "/tmp/cux"

static void small(void)
{
    OUT("cba\n\nfe", 0, "abc\n\nef", B("rev"));
    OUT("\303\251a\n", 0, "a\303\251\n", B("rev"));
    OUT("c\nb\na\n", 0, "a\nb\nc\n", B("tac"));
    OUT("cb\na\n", 0, "a\nb\nc", B("tac"));
    OUT("", 0, "", B("tac"));

    OUT("abcd\nefgh\nij\n", 0, "abcdefghij\n", B("fold"), "-w", "4");
    OUT("abc\ndef\n", 0, "abcdef\n", B("fold"), "-3");
    OUT("one \ntwo \nthree\n", 0, "one two three\n", B("fold"), "-s", "-w", "5");
    OUT("\tab\ncd\n", 0, "\tabcd\n", B("fold"), "-w", "10");
    OUT("\tabcd\n", 0, "\tabcd\n", B("fold"), "-b", "-w", "10");
    OUT("short\n", 0, "short\n", B("fold"));
    ERR("invalid width", 1, NULL, B("fold"), "-w", "0");

    prog_write_file(D "/p1", "a\nb\nc\n");
    prog_write_file(D "/p2", "1\n2\n");
    OUT("a\t1\nb\t2\nc\t\n", 0, NULL, B("paste"), D "/p1", D "/p2");
    OUT("a,1\nb,2\nc,\n", 0, NULL, B("paste"), "-d", ",", D "/p1", D "/p2");
    OUT("a\tb\tc\n1\t2\n", 0, NULL, B("paste"), "-s", D "/p1", D "/p2");
    OUT("a:b;c\n", 0, NULL, B("paste"), "-s", "-d", ":;", D "/p1");
    OUT("x\ta\ny\tb\n\tc\n", 0, "x\ny\n", B("paste"), "-", D "/p1");
    OUT("x y\n", 0, "x\ny\n", B("paste"), "-s", "-d", " ");

    prog_write_file(D "/c1", "a\nb\nd\n");
    prog_write_file(D "/c2", "b\nc\nd\ne\n");
    OUT("a\n\t\tb\n\tc\n\t\td\n\te\n", 0, NULL, B("comm"), D "/c1", D "/c2");
    OUT("b\nd\n", 0, NULL, B("comm"), "-12", D "/c1", D "/c2");
    OUT("a\n\tc\n\te\n", 0, NULL, B("comm"), "-3", D "/c1", D "/c2");
    OUT("a\n", 0, "b\nc\nd\ne\n", B("comm"), "-23", D "/c1", "-");
    ERR("usage", 1, NULL, B("comm"), D "/c1");

    OUT("     1\ta\n       \n     2\tb\n", 0, "a\n\nb\n", B("nl"));
    OUT("     1\ta\n     2\t\n     3\tb\n", 0, "a\n\nb\n", B("nl"), "-b", "a");
    OUT("001:a\n002:b\n", 0, "a\nb\n", B("nl"), "-n", "rz", "-w", "3", "-s", ":");
    OUT("10 \ta\n15 \tb\n", 0, "a\nb\n", B("nl"), "-n", "ln", "-w", "3", "-v", "10", "-i", "5");
    OUT("       x\n     1\tyes\n", 0, "x\nyes\n", B("nl"), "-b", "py");
    ERR("invalid body numbering", 1, NULL, B("nl"), "-b", "q");

    OUT("a       b\n", 0, "a\tb\n", B("expand"));
    OUT("a   b\n", 0, "a\tb\n", B("expand"), "-t", "4");
    OUT("ab  c     d\n", 0, "ab\tc\td\n", B("expand"), "-t", "4,10");
    OUT("        x\n", 0, "\tx\n", B("expand"));
    ERR("invalid tab list", 1, NULL, B("expand"), "-t", "4,2");
    OUT("\tx\n", 0, "        x\n", B("unexpand"));
    OUT("\t  x  y\n", 0, "          x  y\n", B("unexpand"));
    OUT("\tx\ty\n", 0, "        x       y\n", B("unexpand"), "-a");
    OUT("\t\tx\n", 0, "        x\n", B("unexpand"), "-t", "4");
    OUT(" x\n", 0, " x\n", B("unexpand"));
    OUT("\tx\n", 0, "    \tx\n", B("unexpand"));
}

static void split(void)
{
    char lines[64] = "";

    for (int i = 1; i <= 5; i++)
        sprintf(lines + strlen(lines), "%d\n", i);
    prog_write_file(D "/s", lines);
    chdir(D);
    OUT("", 0, NULL, B("split"), "-l", "2", "s");
    CHECK(file_is(D "/xaa", "1\n2\n") && file_is(D "/xab", "3\n4\n") && file_is(D "/xac", "5\n") &&
          !exists(D "/xad"), "split -l 2");
    OUT("", 0, NULL, B("split"), "-b", "4", "-d", "s", "pre");
    CHECK(file_is(D "/pre00", "1\n2\n") && file_is(D "/pre01", "3\n4\n") && file_is(D "/pre02", "5\n"), "split -b -d");
    OUT("", 0, "abcdef", B("split"), "-b", "3", "-a", "3", "-", "q");
    CHECK(file_is(D "/qaaa", "abc") && file_is(D "/qaab", "def"), "split stdin -a 3");
    ERR("invalid number of lines", 1, NULL, B("split"), "-l", "0", "s");
    chdir("/");
}

static void sums(void)
{
    prog_write_file(D "/abc", "abc");
    prog_write_file(D "/e", "");
    OUT("4294967295 0\n", 0, "", B("cksum"));
    OUT("1219131554 3\n", 0, "abc", B("cksum"));
    OUT("3733384285 12\n", 0, "hello world\n", B("cksum"));
    OUT("1219131554 3 " D "/abc\n4294967295 0 " D "/e\n", 0, NULL, B("cksum"), D "/abc", D "/e");
    ERR("No such file", 1, NULL, B("cksum"), D "/nope");
    OUT("900150983cd24fb0d6963f7d28e17f72  -\n", 0, "abc", B("md5sum"));
    OUT("d41d8cd98f00b204e9800998ecf8427e  " D "/e\n", 0, NULL, B("md5sum"), D "/e");
    OUT("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  " D "/abc\n", 0, NULL,
        B("sha256sum"), D "/abc");
    OUT("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1  -\n", 0,
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", B("sha256sum"));
    prog_write_file(D "/list", "900150983cd24fb0d6963f7d28e17f72  " D "/abc\n"
                               "d41d8cd98f00b204e9800998ecf8427e  " D "/e\n");
    OUT(D "/abc: OK\n" D "/e: OK\n", 0, NULL, B("md5sum"), "-c", D "/list");
    OUT("", 0, NULL, B("md5sum"), "-c", "--status", D "/list");
    prog_write_file(D "/e", "changed");
    OUT(D "/abc: OK\n" D "/e: FAILED\n", 1, NULL, B("md5sum"), "-c", D "/list");
    OUT(D "/e: FAILED\n", 1, NULL, B("md5sum"), "-c", "--quiet", D "/list");
    ERR("no properly formatted", 1, "garbage\n", B("sha256sum"), "-c");
}

int main(void)
{
    fixture_dir(D);
    small();
    split();
    sums();
    chdir("/");
    remove_tree(D);
    return prog_done("text");
}
