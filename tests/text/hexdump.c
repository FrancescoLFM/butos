/* hexdump: default, -C, -b, -c, -d, -o, -x, -n, -s, repeated lines */
#include "tt.h"

#define H BIN "hexdump"
#define HX "data/hx.dat"     /* "hello world, this is hexdump\001\377" */

int main(void)
{
    EXPECT_OUT("0000000 6568 6c6c 206f 6f77 6c72 2c64 7420 6968\n0000010 2073 7369 6820 7865 7564 706d ff01     \n"
               "000001e\n", 0, NULL, H, HX);
    EXPECT_OUT("00000000  68 65 6c 6c 6f 20 77 6f  72 6c 64 2c 20 74 68 69  |hello world, thi|\n"
               "00000010  73 20 69 73 20 68 65 78  64 75 6d 70 01 ff        |s is hexdump..|\n0000001e\n", 0, NULL,
               H, "-C", HX);
    EXPECT_OUT("0000000 150 145 154 154 157 040 167 157 162 154 144 054 040 164 150 151\n"
               "0000010 163 040 151 163 040 150 145 170 144 165 155 160 001 377        \n000001e\n", 0, NULL, H,
               "-b", HX);
    EXPECT_OUT("0000000   h   e   l   l   o       w   o   r   l   d   ,       t   h   i\n"
               "0000010   s       i   s       h   e   x   d   u   m   p 001 377        \n000001e\n", 0, NULL, H,
               "-c", HX);
    EXPECT_OUT("0000000   25960   27756   08303   28535   27762   11364   29728   26984\n"
               "0000010   08307   29545   26656   30821   30052   28781   65281        \n000001e\n", 0, NULL, H,
               "-d", HX);
    EXPECT_OUT("0000000  062550  066154  020157  067567  066162  026144  072040  064550\n"
               "0000010  020163  071551  064040  074145  072544  070155  177401        \n000001e\n", 0, NULL, H,
               "-o", HX);
    EXPECT_OUT("0000000    6568    6c6c    206f    6f77    6c72    2c64    7420    6968\n"
               "0000010    2073    7369    6820    7865    7564    706d    ff01        \n000001e\n", 0, NULL, H,
               "-x", HX);
    EXPECT_OUT("00000003  6c 6f 20 77 6f                                    |lo wo|\n00000008\n", 0, NULL, H,
               "-C", "-n", "5", "-s", "3", HX);
    EXPECT_OUT("0000000 6261 0063                              \n0000003\n", 0, "abc", H);
    EXPECT_OUT("00000000  61 61 61 61 61 61 61 61  61 61 61 61 61 61 61 61  |aaaaaaaaaaaaaaaa|\n*\n"
               "00000020  62                                                |b|\n00000021\n", 0,
               "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab", H, "-C");
    EXPECT_OUT("00000000  61 61 61 61 61 61 61 61  61 61 61 61 61 61 61 61  |aaaaaaaaaaaaaaaa|\n"
               "00000010  61 61 61 61 61 61 61 61  61 61 61 61 61 61 61 61  |aaaaaaaaaaaaaaaa|\n00000020\n", 0,
               "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", H, "-Cv");
    EXPECT_OUT("", 0, "", H, "-C");
    return prog_done("hexdump");
}
