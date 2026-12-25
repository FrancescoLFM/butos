/*
 * Data written in one boot is there in the next one (make test boots twice):
 * checks the file left by the previous run, if any, then writes it again
 * with the next generation number.
 */
#include "rt.h"

#define FILE "/test/persist.dat"
#define SIZE 9000

static char buf[SIZE + 1], expect[SIZE];

static void fill(int gen)
{
    for (int i = 0; i < SIZE; i++)
        expect[i] = (char) ('A' + (i * 7 + gen) % 26);
    rt_snprintf(expect, 16, "gen %d ", gen);
}

int main(int argc, char **argv, char **envp)
{
    int gen = 0;
    long n;

    (void) argc;
    (void) argv;
    (void) envp;

    n = read_file(FILE, buf, sizeof(buf));
    if (n >= 0) {
        CHECK_EQ(n, SIZE);
        CHECK(!memcmp(buf, "gen ", 4));
        for (char *p = buf + 4; *p >= '0' && *p <= '9'; p++)
            gen = gen * 10 + (*p - '0');
        fill(gen);
        CHECK(!memcmp(buf, expect, SIZE));
        rt_printf("persist: found generation %d\n", gen);
        gen++;
    } else {
        CHECK_EQ(n, -ENOENT);
    }
    fill(gen);
    CHECK_EQ(write_file(FILE, expect, SIZE), SIZE);
    CHECK_EQ(sc0(sync), 0);
    return 0;
}
