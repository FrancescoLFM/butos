/* Small <stdlib.h> functions: arithmetic, sorting, searching */

#include <stdlib.h>
#include <string.h>
#include <stdint.h>

int abs(int a) { return a < 0 ? -a : a; }
long labs(long a) { return a < 0 ? -a : a; }
long long llabs(long long a) { return a < 0 ? -a : a; }

div_t div(int a, int b)
{
    div_t r;
    r.quot = a / b;
    r.rem = a % b;
    return r;
}

ldiv_t ldiv(long a, long b)
{
    ldiv_t r;
    r.quot = a / b;
    r.rem = a % b;
    return r;
}

lldiv_t lldiv(long long a, long long b)
{
    lldiv_t r;
    r.quot = a / b;
    r.rem = a % b;
    return r;
}

void *bsearch(const void *key, const void *base, size_t n, size_t size,
              int (*cmp)(const void *, const void *))
{
    const char *b = base;

    while (n) {
        const char *mid = b + (n / 2) * size;
        int c = cmp(key, mid);
        if (!c)
            return (void *) mid;
        if (c > 0) {
            b = mid + size;
            n -= n / 2 + 1;
        } else
            n /= 2;
    }
    return NULL;
}

/* ---- qsort: introsort-like (median of three quicksort, insertion sort, heapsort fallback) ---- */

typedef int (*cmp3_t)(const void *, const void *, void *);

static void swap(char *a, char *b, size_t size)
{
    char t[64];

    while (size) {
        size_t k = size < sizeof t ? size : sizeof t;
        memcpy(t, a, k);
        memcpy(a, b, k);
        memcpy(b, t, k);
        a += k;
        b += k;
        size -= k;
    }
}

static void sift(char *base, size_t start, size_t n, size_t size, cmp3_t cmp, void *arg)
{
    size_t root = start;

    for (;;) {
        size_t child = 2 * root + 1;
        if (child >= n)
            return;
        if (child + 1 < n && cmp(base + child * size, base + (child + 1) * size, arg) < 0)
            child++;
        if (cmp(base + root * size, base + child * size, arg) >= 0)
            return;
        swap(base + root * size, base + child * size, size);
        root = child;
    }
}

static void heapsort_r(char *base, size_t n, size_t size, cmp3_t cmp, void *arg)
{
    size_t i;

    for (i = n / 2; i-- > 0; )
        sift(base, i, n, size, cmp, arg);
    for (i = n; i-- > 1; ) {
        swap(base, base + i * size, size);
        sift(base, 0, i, size, cmp, arg);
    }
}

static void insertion(char *base, size_t n, size_t size, cmp3_t cmp, void *arg)
{
    size_t i, j;

    for (i = 1; i < n; i++)
        for (j = i; j > 0 && cmp(base + (j - 1) * size, base + j * size, arg) > 0; j--)
            swap(base + (j - 1) * size, base + j * size, size);
}

static void sort(char *base, size_t n, size_t size, cmp3_t cmp, void *arg, int depth)
{
    while (n > 12) {
        char *lo = base, *hi = base + (n - 1) * size, *mid = base + (n / 2) * size;
        size_t i, j;

        if (depth-- <= 0) {
            heapsort_r(base, n, size, cmp, arg);
            return;
        }
        /* median of three into position 0 */
        if (cmp(mid, lo, arg) < 0)
            swap(mid, lo, size);
        if (cmp(hi, mid, arg) < 0) {
            swap(hi, mid, size);
            if (cmp(mid, lo, arg) < 0)
                swap(mid, lo, size);
        }
        swap(base, mid, size);
        /* Hoare partition around base[0] */
        i = 0;
        j = n;
        for (;;) {
            do
                i++;
            while (i < n && cmp(base + i * size, base, arg) < 0);
            do
                j--;
            while (cmp(base + j * size, base, arg) > 0);
            if (i >= j)
                break;
            swap(base + i * size, base + j * size, size);
        }
        swap(base, base + j * size, size);
        /* recurse into the smaller part */
        if (j < n - j - 1) {
            sort(base, j, size, cmp, arg, depth);
            base += (j + 1) * size;
            n -= j + 1;
        } else {
            sort(base + (j + 1) * size, n - j - 1, size, cmp, arg, depth);
            n = j;
        }
    }
    insertion(base, n, size, cmp, arg);
}

void qsort_r(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *, void *), void *arg)
{
    int depth = 0;
    size_t k;

    if (n < 2 || !size)
        return;
    for (k = n; k; k >>= 1)
        depth += 2;
    sort(base, n, size, cmp, arg, depth);
}

static int call2(const void *a, const void *b, void *f)
{
    return (*(int (**)(const void *, const void *)) f)(a, b);
}

void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
    qsort_r(base, n, size, call2, &cmp);
}

/* ---- random numbers ---- */

static uint64_t rng_state = 1;

static uint32_t rng_next(uint64_t *s)
{
    /* PCG-like 64-bit LCG, high bits */
    *s = *s * 6364136223846793005ULL + 1442695040888963407ULL;
    return (uint32_t) (*s >> 33);
}

int rand(void)
{
    return (int) (rng_next(&rng_state) & RAND_MAX);
}

void srand(unsigned seed)
{
    rng_state = (uint64_t) seed - 1;
}

int rand_r(unsigned *seed)
{
    uint64_t s = *seed;
    int r = (int) (rng_next(&s) & RAND_MAX);
    *seed = (unsigned) s;
    return r;
}

long random(void)
{
    return rand();
}

void srandom(unsigned seed)
{
    srand(seed);
}

char *initstate(unsigned seed, char *state, size_t n)
{
    (void) state;
    (void) n;
    srand(seed);
    return state;
}

char *setstate(char *state)
{
    return state;
}

/* drand48 family: 48-bit LCG as specified by POSIX */
static unsigned short x48[3] = { 0x330e, 0, 0 };
static unsigned short a48[3] = { 0xe66d, 0xdeec, 0x5 };
static unsigned short c48 = 0xb;

static uint64_t next48(unsigned short x[3])
{
    uint64_t a = a48[0] | (uint64_t) a48[1] << 16 | (uint64_t) a48[2] << 32;
    uint64_t v = x[0] | (uint64_t) x[1] << 16 | (uint64_t) x[2] << 32;

    v = (v * a + c48) & 0xffffffffffffULL;
    x[0] = (unsigned short) v;
    x[1] = (unsigned short) (v >> 16);
    x[2] = (unsigned short) (v >> 32);
    return v;
}

double erand48(unsigned short x[3])
{
    return (double) next48(x) / 281474976710656.0;
}

double drand48(void)
{
    return erand48(x48);
}

long nrand48(unsigned short x[3])
{
    return (long) (next48(x) >> 17);
}

long lrand48(void)
{
    return nrand48(x48);
}

long jrand48(unsigned short x[3])
{
    return (long) (int32_t) (next48(x) >> 16);
}

long mrand48(void)
{
    return jrand48(x48);
}

void srand48(long seed)
{
    x48[0] = 0x330e;
    x48[1] = (unsigned short) seed;
    x48[2] = (unsigned short) (seed >> 16);
    a48[0] = 0xe66d;
    a48[1] = 0xdeec;
    a48[2] = 0x5;
    c48 = 0xb;
}

unsigned short *seed48(unsigned short s[3])
{
    static unsigned short old[3];
    memcpy(old, x48, sizeof old);
    memcpy(x48, s, sizeof x48);
    return old;
}

void lcong48(unsigned short p[7])
{
    memcpy(x48, p, 3 * sizeof *p);
    memcpy(a48, p + 3, 3 * sizeof *p);
    c48 = p[6];
}

unsigned arc4random(void)
{
    static uint64_t s;
    static int seeded;

    if (!seeded) {
        s = (uint64_t) (uintptr_t) &s ^ 0x9e3779b97f4a7c15ULL ^ (uint64_t) rng_state;
        seeded = 1;
    }
    return rng_next(&s) ^ (rng_next(&s) << 1);
}

unsigned arc4random_uniform(unsigned n)
{
    unsigned r, min;

    if (n < 2)
        return 0;
    min = -n % n;
    do
        r = arc4random();
    while (r < min);
    return r % n;
}

void arc4random_buf(void *buf, size_t n)
{
    unsigned char *p = buf;
    while (n--)
        *p++ = (unsigned char) arc4random();
}

/* ---- a64l / l64a ---- */

static const char b64[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

long a64l(const char *s)
{
    unsigned long v = 0;
    int i;

    for (i = 0; i < 6 && *s; i++, s++) {
        const char *p = strchr(b64, *s);
        if (!p)
            break;
        v |= (unsigned long) (p - b64) << (6 * i);
    }
    return (long) (int32_t) v;
}

char *l64a(long x)
{
    static char s[7];
    unsigned long v = (uint32_t) x;
    int i;

    for (i = 0; v && i < 6; i++, v >>= 6)
        s[i] = b64[v & 63];
    s[i] = 0;
    return s;
}
