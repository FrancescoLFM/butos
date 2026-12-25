/* nc, on both sides of a connection */

#include "tcp.h"

static int sh(const char *cmd)
{
    int st = system(cmd);

    CHECK(WIFEXITED(st));
    if (WEXITSTATUS(st) != 0)
        fprintf(stderr, "%s: status %d\n", cmd, WEXITSTATUS(st));
    return WEXITSTATUS(st);
}

int main(void)
{
    CHECK_EQ(sh("mkdir -p /tmp/nc && cd /tmp/nc && cp /bin/sh big && echo hi > hi"), 0);
    CHECK_EQ(chdir("/tmp/nc"), 0);
    /* Both ways at once, more than any buffer holds */
    CHECK_EQ(sh("nc -l 127.0.0.1 7001 < big > a & sleep 0.3; nc 127.0.0.1 7001 < big > b; wait; "
                "cmp a big && cmp b big"), 0);
    /* The connection stays until the other side is done too */
    CHECK_EQ(sh("{ cat > a; echo bye; } < /dev/null | nc -l 7002 > b & sleep 0.3; "
                "test \"$(nc localhost 7002 < hi)\" = bye; r=$?; wait; cmp b hi && exit $r"), 0);
    CHECK_EQ(sh("nc -U -l sock > a < /dev/null & sleep 0.3; nc -U sock < hi; wait; cmp a hi"), 0);
    CHECK_EQ(sh("nc -u -w 1 -l 7003 > a < /dev/null & sleep 0.3; nc -u -w 1 localhost 7003 < hi; wait; cmp a hi"), 0);
    CHECK_EQ(sh("nc -l 7005 < /dev/null > /dev/null & sleep 0.3; nc -z localhost 7004-7006 > a; wait; "
                "test \"$(cat a)\" = 'localhost port 7005 open'"), 0);
    CHECK(system("nc localhost 7004 2> /dev/null < /dev/null") != 0);
    CHECK_EQ(chdir("/"), 0);
    CHECK_EQ(sh("rm -r /tmp/nc"), 0);
    return 0;
}
