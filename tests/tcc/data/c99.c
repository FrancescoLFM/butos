/* C99 features compiled by tcc */
#include <stdbool.h>
#include <stdint.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdarg.h>

struct point { int x, y; };
union num { int i; float f; };

#define LOG(fmt, ...) printf("[log] " fmt "\n", __VA_ARGS__)
#define COUNT(...) (sizeof((int[]){ __VA_ARGS__ }) / sizeof(int))

static int sum(int n, ...)
{
    va_list ap;
    int s = 0;

    va_start(ap, n);
    for (int i = 0; i < n; i++)
        s += va_arg(ap, int);
    va_end(ap);
    return s;
}

static int vla_sum(int n, int m, int a[n][m])
{
    int s = 0;
    for (int i = 0; i < n; i++)
        for (int j = 0; j < m; j++)
            s += a[i][j];
    return s;
}

static inline int sq(int v) { return v * v; }

int main(void)
{
    int arr[10] = { [2] = 5, [7] = 9, [9] = 1 };
    struct point p = { .y = 2, .x = 1 };
    struct point *cp = &(struct point){ .x = 10, .y = 20 };
    union num u = { .f = 1.0f };
    long long a = 123456789012345LL, b = -987654321LL;
    unsigned long long ua = 18446744073709551615ULL;
    int n = 3, m = 4;
    int vla[n][m];
    bool flag = true;
    int64_t i64 = INT64_MIN;
    _Bool z = 0;

    for (int i = 0; i < n; i++)
        for (int j = 0; j < m; j++)
            vla[i][j] = i * m + j;
    printf("arr %d %d %d %d\n", arr[2], arr[7], arr[9], arr[0]);
    printf("point %d %d cl %d %d\n", p.x, p.y, cp->x, cp->y);
    printf("union %08x\n", (unsigned) u.i);
    printf("ll %lld %lld %lld %lld\n", a * 3, a / b, a % 1000003, a >> 7);
    printf("ull %llu %llx\n", ua / 7, ua >> 4);
    printf("i64 %" PRId64 " %" PRIu64 "\n", i64, (uint64_t) 1 << 63);
    printf("vla %d sizeof %zu\n", vla_sum(n, m, vla), sizeof(vla));
    printf("bool %d %d\n", flag, z);
    LOG("%s=%d", "sq", sq(12));
    printf("count %zu sum %d\n", COUNT(1, 2, 3, 4), sum(4, 1, 2, 3, 4));
    printf("func %s\n", __func__);
    // line comment
    for (int i = 0; i < 2; i++) {
        int k = i * 2;
        printf("k%d ", k);
    }
    printf("\n");
    printf("double %.3f\n", (double) a / 1e12);
    return 0;
}
