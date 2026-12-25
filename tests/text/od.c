/* od: POSIX default, -t types, -A, -j, -N, legacy options, repeats */
#include "tt.h"

#define O BIN "od"
#define HC "data/hc.dat"     /* "ab\n\t\001\377\0 c" */

int main(void)
{
    EXPECT_OUT("0000000 061141 004412 177401 020000 000143\n0000011\n", 0, NULL, O, HC);
    EXPECT_OUT("0000000   a   b  \\n  \\t 001 377  \\0       c\n0000011\n", 0, NULL, O, "-c", HC);
    EXPECT_OUT("000000 61 62 0a 09 01 ff 00 20 63                       >ab..... c<\n000009\n", 0, NULL, O,
               "-A", "x", "-t", "x1z", HC);
    EXPECT_OUT("0000000   97   98   10    9    1   -1    0   32   99\n"
               "          61   62   0a   09   01   ff   00   20   63\n0000009\n", 0, NULL, O, "-t", "d1",
               "-t", "x1", "-A", "d", HC);
    EXPECT_OUT(" 25185  2314 65281\n", 0, NULL, O, "-A", "n", "-t", "u2", "-N", "6", HC);
    EXPECT_OUT("0000002 012 011 001\n0000005\n", 0, NULL, O, "-b", "-j", "2", "-N", "3", HC);
    EXPECT_OUT("0000000   a   b  nl  ht soh del nul  sp   c\n0000011\n", 0, NULL, O, "-t", "a", HC);
    EXPECT_OUT("0000000 01102461141 04000177401 00000000143\n0000011\n", 0, NULL, O, "-t", "o4", HC);
    EXPECT_OUT("0000000 6261 090a ff01 2000 0063\n0000011\n", 0, NULL, O, "-x", HC);
    WRITE_BIN("/tmp/od1.bin", "\001\000\377\377");
    EXPECT_OUT("0000000      1     -1\n0000004\n", 0, NULL, O, "-s", "/tmp/od1.bin");
    WRITE_BIN("/tmp/od1.bin", "\001\000\000\000\377\377\377\377");
    EXPECT_OUT("0000000 00000001 ffffffff\n0000010\n", 0, NULL, O, "-t", "x4", "/tmp/od1.bin");
    WRITE_BIN("/tmp/od1.bin", "\0\0\0\0\0\0\360\077\0\0\0\0\0\0\0\300");
    EXPECT_OUT("0000000                       1                      -2\n0000020\n", 0, NULL, O, "-t", "f8",
               "/tmp/od1.bin");
    unlink("/tmp/od1.bin");
    EXPECT_OUT("0000000 000000 000000 000000 000000 000000 000000 000000 000000\n*\n0000040\n", 0, NULL, O, "-N",
               "32", "/dev/zero");
    EXPECT_OUT("0000000\n", 0, "", O);
    EXPECT_OUT(NULL, 1, NULL, O, "-t", "q", HC);
    return prog_done("od");
}
