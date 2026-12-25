/* cmp: first difference, -l, -s, skips, EOF, exit status */
#include "tt.h"

#define C BIN "cmp"

int main(void)
{
    prog_write_file("/tmp/c1.txt", "line1\nline2\nabc\n");
    prog_write_file("/tmp/c2.txt", "line1\nline2\nabd\n");
    prog_write_file("/tmp/c3.txt", "line1\n");
    EXPECT_OUT("", 0, NULL, C, "/tmp/c1.txt", "/tmp/c1.txt");
    EXPECT_OUT("/tmp/c1.txt /tmp/c2.txt differ: char 15, line 3\n", 1, NULL, C, "/tmp/c1.txt", "/tmp/c2.txt");
    EXPECT_OUT("15 143 144\n", 1, NULL, C, "-l", "/tmp/c1.txt", "/tmp/c2.txt");
    EXPECT_OUT("", 1, NULL, C, "-s", "/tmp/c1.txt", "/tmp/c2.txt");
    EXPECT_OUT("", 0, NULL, C, "-s", "/tmp/c1.txt", "/tmp/c1.txt");
    EXPECT_OUT("", 1, NULL, C, "/tmp/c1.txt", "/tmp/c3.txt");      /* EOF message on stderr */
    EXPECT_OUT("", 0, NULL, C, "-n", "14", "/tmp/c1.txt", "/tmp/c2.txt");
    EXPECT_OUT("", 0, NULL, C, "/tmp/c1.txt", "/tmp/c2.txt", "15", "15");
    EXPECT_OUT("/tmp/c2.txt - differ: char 15, line 3\n", 1, "line1\nline2\nabc\n", C, "/tmp/c2.txt", "-");
    prog_write_file("/tmp/c4.txt", "abc");
    prog_write_file("/tmp/c5.txt", "bbd");
    EXPECT_OUT("1 141 142\n3 143 144\n", 1, NULL, C, "-l", "/tmp/c4.txt", "/tmp/c5.txt");
    unlink("/tmp/c4.txt");
    unlink("/tmp/c5.txt");
    EXPECT_OUT(NULL, 2, NULL, C, "/tmp/c1.txt", "/no/such/file");
    EXPECT_OUT(NULL, 2, NULL, C, "/tmp/c1.txt");
    unlink("/tmp/c1.txt");
    unlink("/tmp/c2.txt");
    unlink("/tmp/c3.txt");
    return prog_done("cmp");
}
