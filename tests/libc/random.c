/* arc4random, getrandom: every process gets other numbers, also after a fork and an exec */

#include <sys/random.h>
#include <sys/wait.h>
#include <unistd.h>
#include "t.h"

int main(int argc, char **argv)
{
    unsigned a[8], b[8], seen[10] = { 0 };
    unsigned char big[1000];
    char tmp[2][20] = { "/tmp/XXXXXX", "/tmp/XXXXXX" };
    int zeros = 0, p[2], st;

    if (argc > 1) {
        arc4random_buf(a, sizeof a);
        write(1, a, sizeof a);
        return 0;
    }
    for (int i = 0; i < 2; i++) {
        pipe(p);
        if (fork() == 0) {
            dup2(p[1], 1);
            execl(argv[0], argv[0], "child", (char *) NULL);
            _exit(1);
        }
        close(p[1]);
        CHECK(read(p[0], i ? b : a, sizeof a) == sizeof a, "child");
        close(p[0]);
        wait(&st);
    }
    CHECK(memcmp(a, b, sizeof a), "two programs got the same numbers");
    pipe(p);
    arc4random();
    for (int i = 0; i < 2; i++)
        if (fork() == 0) {
            a[0] = arc4random();
            write(p[1], a, 4);
            _exit(0);
        }
    CHECK(read(p[0], a, 4) == 4 && read(p[0], b, 4) == 4 && a[0] != b[0], "two children got the same number");
    while (wait(&st) > 0)
        ;
    for (int i = 0; i < 10000; i++)
        seen[arc4random_uniform(10)]++;
    for (int i = 0; i < 10; i++)
        CHECK(seen[i] > 800 && seen[i] < 1200, "%d came out %u times", i, seen[i]);
    memset(big, 0, sizeof big);
    CHECK(getrandom(big, sizeof big, 0) == sizeof big, "getrandom");
    for (unsigned i = 0; i < sizeof big; i++)
        zeros += big[i] == 0;
    CHECK(zeros < 30, "%d zeros", zeros);
    CHECK(getrandom(big, 1, 0x100) < 0 && errno == EINVAL, "flags");
    CHECK(getentropy(big, 256) == 0 && getentropy(big, 257) < 0 && errno == EIO, "getentropy");
    for (int i = 0; i < 2; i++) {
        close(mkstemp(tmp[i]));
        unlink(tmp[i]);
    }
    CHECK(strcmp(tmp[0], tmp[1]), "mkstemp");
    return t_done("random");
}
