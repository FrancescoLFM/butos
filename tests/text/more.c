/* more: without a terminal on stdout it copies its input */
#include "tt.h"

#define M BIN "more"

int main(void)
{
    EXPECT_OUT("one\ntwo\n", 0, "one\ntwo\n", M);
    EXPECT_OUT("hello world, this is hexdump\001\377", 0, NULL, M, "data/hx.dat");
    EXPECT_OUT("::::::::::::::\ndata/d1.txt\n::::::::::::::\na\nb\nc\nd\ne\nf\ng\nh\ni\nj\nk\nl\nm\nn\n"
               "::::::::::::::\ndata/hc.dat\n::::::::::::::\nab\n\t\001\377", 0, NULL, M, "data/d1.txt",
               "data/hc.dat");
    EXPECT_OUT(NULL, 1, NULL, M, "/no/such/file");
    return prog_done("more");
}
