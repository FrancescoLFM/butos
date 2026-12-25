/* uname: every field matches uname(2) */
#include "systest.h"
#include <sys/utsname.h>

int main(void)
{
    struct utsname u;
    char exp[512];

    if (uname(&u) < 0) {
        printf("FAIL uname(2): %s\n", strerror(errno));
        return 1;
    }
    snprintf(exp, sizeof(exp), "%s\n", u.sysname);
    EXPECT_OUT(exp, 0, NULL, "/bin/uname");
    EXPECT_OUT(exp, 0, NULL, "/bin/uname", "-s");
    snprintf(exp, sizeof(exp), "%s\n", u.nodename);
    EXPECT_OUT(exp, 0, NULL, "/bin/uname", "-n");
    snprintf(exp, sizeof(exp), "%s\n", u.release);
    EXPECT_OUT(exp, 0, NULL, "/bin/uname", "-r");
    snprintf(exp, sizeof(exp), "%s\n", u.version);
    EXPECT_OUT(exp, 0, NULL, "/bin/uname", "-v");
    snprintf(exp, sizeof(exp), "%s\n", u.machine);
    EXPECT_OUT(exp, 0, NULL, "/bin/uname", "-m");
    snprintf(exp, sizeof(exp), "%s %s\n", u.sysname, u.machine);
    EXPECT_OUT(exp, 0, NULL, "/bin/uname", "-sm");
    EXPECT_OUT(exp, 0, NULL, "/bin/uname", "-m", "-s");
    snprintf(exp, sizeof(exp), "%s %s %s %s %s %s\n", u.sysname, u.nodename, u.release, u.version,
             u.machine, u.sysname);
    EXPECT_OUT(exp, 0, NULL, "/bin/uname", "-a");
    EXPECT_OUT("", 2, NULL, "/bin/uname", "-z");
    EXPECT_OUT("", 2, NULL, "/bin/uname", "extra");
    return prog_done("uname");
}
