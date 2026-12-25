/* dmesg: the kernel log is not empty */
#include "systest.h"

int main(void)
{
    int st;
    char *out = RUN(&st, "/bin/dmesg");

    CHECK(st == 0, "dmesg status %d", st);
    CHECK(strlen(out) > 10, "dmesg output too short: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/dmesg", "-s", "16");
    CHECK(st == 0 && strlen(out) <= 17, "dmesg -s 16: [%s]", out);
    free(out);
    EXPECT_OUT("", 2, NULL, "/bin/dmesg", "-x");
    return prog_done("dmesg");
}
