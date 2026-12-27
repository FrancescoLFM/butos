/* malloc stress: 32 MiB in total through small, medium and mmap'd blocks */

#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include "t.h"

#define BIG     32
#define SMALL   20000

static unsigned seed = 1;

static unsigned rnd(void)
{
    seed = seed * 1103515245u + 12345u;
    return seed >> 8;
}

static int check(const unsigned char *p, size_t n, unsigned char v)
{
    size_t i;
    for (i = 0; i < n; i++)
        if (p[i] != (unsigned char) (v + i))
            return 0;
    return 1;
}

static void fill(unsigned char *p, size_t n, unsigned char v)
{
    size_t i;
    for (i = 0; i < n; i++)
        p[i] = (unsigned char) (v + i);
}

int main(void)
{
    static unsigned char *big[BIG], *small[SMALL];
    static size_t ssz[SMALL];
    size_t total = 0;
    int i, ok = 1, round;
    void *brk0 = sbrk(0), *brk1;
    unsigned char *r = NULL;
    size_t rsz = 0;

    /* 32 blocks of 1 MiB: mmap'd */
    for (i = 0; i < BIG; i++) {
        big[i] = malloc(1 << 20);
        CHECK(big[i] != NULL, "malloc 1 MiB #%d", i);
        if (!big[i])
            return t_done("malloc");
        fill(big[i], 1 << 20, (unsigned char) i);
        total += 1 << 20;
    }
    for (i = 0; i < BIG; i++)
        ok &= check(big[i], 1 << 20, (unsigned char) i);
    CHECK(ok, "big blocks intact");
    for (i = 0; i < BIG; i++)
        free(big[i]);

    /* many small blocks, freed and reallocated in random order */
    for (round = 0; round < 3; round++) {
        for (i = 0; i < SMALL; i++) {
            if (small[i] && (rnd() & 1)) {
                ok &= check(small[i], ssz[i], (unsigned char) i);
                free(small[i]);
                small[i] = NULL;
            }
            if (!small[i]) {
                ssz[i] = rnd() % 600 + 1;
                small[i] = malloc(ssz[i]);
                if (!small[i]) {
                    ok = 0;
                    break;
                }
                if ((uintptr_t) small[i] & 15)
                    ok = 0;
                fill(small[i], ssz[i], (unsigned char) i);
                total += ssz[i];
            }
        }
    }
    CHECK(ok, "small blocks intact and aligned");
    for (i = 0; i < SMALL; i++) {
        ok &= !small[i] || check(small[i], ssz[i], (unsigned char) i);
        free(small[i]);
    }
    CHECK(ok, "small blocks intact at the end");

    /* a block growing by realloc up to 16 MiB */
    for (rsz = 4096; rsz <= (16u << 20); rsz *= 2) {
        unsigned char *n = realloc(r, rsz);
        CHECK(n != NULL, "realloc %zu", rsz);
        if (!n)
            break;
        ok &= rsz == 4096 || check(n, rsz / 2, 7);
        r = n;
        fill(r, rsz, 7);
    }
    CHECK(ok, "realloc keeps data");
    free(r);
    total += 16u << 20;

    /* memory is reused: the brk heap does not keep growing */
    brk1 = sbrk(0);
    for (i = 0; i < 1000; i++)
        free(malloc(rnd() % 100000 + 1));
    CHECK((char *) sbrk(0) - (char *) brk1 < (8 << 20), "heap reuse (grew %ld)", (long) ((char *) sbrk(0) - (char *) brk1));
    CHECK(brk0 != (void *) -1, "sbrk");
    CHECK(total >= (32u << 20), "total %zu", total);

    r = calloc(1 << 20, 3);
    CHECK(r != NULL && r[0] == 0 && r[(3 << 20) - 1] == 0, "calloc 3 MiB");
    free(r);
    {
        void *(*volatile mf)(size_t) = malloc;
        errno = 0;
        CHECK(mf((size_t) -1 - 8192) == NULL && errno == ENOMEM, "malloc huge -> ENOMEM");
    }
    return t_done("malloc");
}
