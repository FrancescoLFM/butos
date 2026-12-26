/* crypt(): the SHA-256 and SHA-512 schemes of Ulrich Drepper's specification,
   which every Unix understands */

#include <crypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sha2.h"

#define SALT_MAX        16
#define ROUNDS_DEFAULT  5000
#define ROUNDS_MIN      1000
#define ROUNDS_MAX      999999999
/* The time grows with the square of the length */
#define KEY_MAX         512

static const char b64[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

static char *put64(char *o, unsigned v, int n)
{
    while (n-- > 0) {
        *o++ = b64[v & 63];
        v >>= 6;
    }
    return o;
}

/* Adds the first n bytes of the endless repetition of the digest */
static void add_repeated(struct __sha2 *s, const unsigned char *digest, size_t dl, size_t n)
{
    for (; n > dl; n -= dl)
        __sha2_update(s, digest, dl);
    __sha2_update(s, digest, n);
}

static void hash(int is512, const char *key, size_t kl, const char *salt, size_t sl, unsigned long rounds,
                 unsigned char *a)
{
    unsigned char b[64], ps[64], ss[64];
    struct __sha2 s;
    size_t dl = is512 ? 64 : 32, i;
    unsigned long r;

    __sha2_init(&s, is512);
    __sha2_update(&s, key, kl);
    __sha2_update(&s, salt, sl);
    __sha2_update(&s, key, kl);
    __sha2_final(&s, b);

    __sha2_init(&s, is512);
    __sha2_update(&s, key, kl);
    __sha2_update(&s, salt, sl);
    add_repeated(&s, b, dl, kl);
    for (i = kl; i > 0; i >>= 1) {
        if (i & 1)
            __sha2_update(&s, b, dl);
        else
            __sha2_update(&s, key, kl);
    }
    __sha2_final(&s, a);

    __sha2_init(&s, is512);
    for (i = 0; i < kl; i++)
        __sha2_update(&s, key, kl);
    __sha2_final(&s, ps);

    __sha2_init(&s, is512);
    for (i = 0; i < 16u + a[0]; i++)
        __sha2_update(&s, salt, sl);
    __sha2_final(&s, ss);

    for (r = 0; r < rounds; r++) {
        __sha2_init(&s, is512);
        if (r & 1)
            add_repeated(&s, ps, dl, kl);
        else
            __sha2_update(&s, a, dl);
        if (r % 3)
            __sha2_update(&s, ss, sl);
        if (r % 7)
            add_repeated(&s, ps, dl, kl);
        if (r & 1)
            __sha2_update(&s, a, dl);
        else
            add_repeated(&s, ps, dl, kl);
        __sha2_final(&s, a);
    }
    explicit_bzero(&s, sizeof s);
    explicit_bzero(ps, sizeof ps);
    explicit_bzero(b, sizeof b);
}

/* The bytes of the digest are taken in a rotating order */
static char *encode(char *o, const unsigned char *a, int is512)
{
    int n = is512 ? 21 : 10, step = is512 ? 21 : 10, i, x = 0, y = step, z = 2 * step;

    for (i = 0; i < n; i++) {
        int t = x;

        o = put64(o, (unsigned) a[x] << 16 | (unsigned) a[y] << 8 | a[z], 4);
        if (is512) {
            x = y + 1;
            y = z + 1;
            z = t + 1;
        } else {
            x = z + 1;
            z = y + 1;
            y = t + 1;
        }
    }
    if (is512)
        return put64(o, a[63], 2);

    return put64(o, (unsigned) a[31] << 8 | a[30], 3);
}

char *crypt(const char *key, const char *setting)
{
    static char out[128];
    unsigned char digest[64];
    unsigned long rounds = ROUNDS_DEFAULT;
    size_t kl = strlen(key), sl;
    const char *salt;
    char *end, *o;
    int is512, custom = 0;

    /* Never equal to the setting, or a disabled account would accept anything */
    strcpy(out, setting[0] == '*' && setting[1] == '0' ? "*1" : "*0");
    if (setting[0] != '$' || (setting[1] != '5' && setting[1] != '6') || setting[2] != '$' || kl > KEY_MAX)
        return out;
    is512 = setting[1] == '6';
    salt = setting + 3;
    if (!strncmp(salt, "rounds=", 7)) {
        if (salt[7] < '0' || salt[7] > '9')
            return out;
        rounds = strtoul(salt + 7, &end, 10);
        if (*end != '$')
            return out;
        salt = end + 1;
        custom = 1;
        if (rounds < ROUNDS_MIN)
            rounds = ROUNDS_MIN;
        if (rounds > ROUNDS_MAX)
            rounds = ROUNDS_MAX;
    }
    sl = strcspn(salt, "$:\n");
    if (sl > SALT_MAX)
        sl = SALT_MAX;

    hash(is512, key, kl, salt, sl, rounds, digest);
    o = out + sprintf(out, "$%c$", setting[1]);
    if (custom)
        o += sprintf(o, "rounds=%lu$", rounds);
    memcpy(o, salt, sl);
    o += sl;
    *o++ = '$';
    *encode(o, digest, is512) = '\0';
    explicit_bzero(digest, sizeof digest);

    return out;
}
