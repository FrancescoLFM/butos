/* hostname: set and get, -s */
#include "systest.h"

int main(void)
{
    char orig[256], now[256];

    if (gethostname(orig, sizeof(orig)) < 0) {
        printf("FAIL gethostname: %s\n", strerror(errno));
        return 1;
    }
    EXPECT_OUT("", 0, NULL, "/bin/hostname", "testhost");
    EXPECT_OUT("testhost\n", 0, NULL, "/bin/hostname");
    CHECK(gethostname(now, sizeof(now)) == 0 && strcmp(now, "testhost") == 0, "gethostname: %s", now);
    EXPECT_OUT("", 0, NULL, "/bin/hostname", "box.example.org");
    EXPECT_OUT("box\n", 0, NULL, "/bin/hostname", "-s");
    EXPECT_OUT("box.example.org\n", 0, NULL, "/bin/hostname");
    prog_write_file("/tmp/hostnm", "# comment\nfromfile\n");
    EXPECT_OUT("", 0, NULL, "/bin/hostname", "-F", "/tmp/hostnm");
    EXPECT_OUT("fromfile\n", 0, NULL, "/bin/hostname");
    unlink("/tmp/hostnm");
    EXPECT_OUT("", 2, NULL, "/bin/hostname", "a", "b");
    EXPECT_OUT("", 0, NULL, "/bin/hostname", orig);
    CHECK(gethostname(now, sizeof(now)) == 0 && strcmp(now, orig) == 0, "restore: %s", now);
    return prog_done("hostname");
}
