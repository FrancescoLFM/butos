/* SHA-1, FIPS 180-4. Not for security any more, only to tell data apart */
#include <string.h>
#include "sha1.h"

#define ROL(x, n)   ((x) << (n) | (x) >> (32 - (n)))

static void transform(uint32_t state[5], const uint8_t *p)
{
    uint32_t w[80], a = state[0], b = state[1], c = state[2], d = state[3], e = state[4];

    for (int i = 0; i < 16; i++, p += 4)
        w[i] = (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3];
    for (int i = 16; i < 80; i++)
        w[i] = ROL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (int i = 0; i < 80; i++) {
        uint32_t f, k, t;

        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5A827999;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDC;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6;
        }
        t = ROL(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = ROL(b, 30);
        b = a;
        a = t;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
}

void SHA1Init(SHA1_CTX *ctx)
{
    static const uint32_t start[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };

    memcpy(ctx->state, start, sizeof(start));
    ctx->count = 0;
}

void SHA1Update(SHA1_CTX *ctx, const uint8_t *data, size_t len)
{
    size_t used = ctx->count % SHA1_BLOCK_LENGTH;

    ctx->count += len;
    if (used > 0) {
        size_t n = SHA1_BLOCK_LENGTH - used;

        if (n > len)
            n = len;
        memcpy(ctx->buffer + used, data, n);
        data += n;
        len -= n;
        if (used + n < SHA1_BLOCK_LENGTH)
            return;
        transform(ctx->state, ctx->buffer);
    }
    for (; len >= SHA1_BLOCK_LENGTH; data += SHA1_BLOCK_LENGTH, len -= SHA1_BLOCK_LENGTH)
        transform(ctx->state, data);
    memcpy(ctx->buffer, data, len);
}

void SHA1Final(uint8_t digest[SHA1_DIGEST_LENGTH], SHA1_CTX *ctx)
{
    static const uint8_t padding[SHA1_BLOCK_LENGTH] = { 0x80 };
    uint64_t bits = ctx->count * 8;
    uint8_t length[8];

    for (int i = 0; i < 8; i++)
        length[i] = (uint8_t) (bits >> (56 - 8 * i));
    SHA1Update(ctx, padding, 1 + (119 - ctx->count % 64) % 64);
    SHA1Update(ctx, length, 8);
    for (int i = 0; i < 20; i++)
        digest[i] = (uint8_t) (ctx->state[i / 4] >> (24 - 8 * (i % 4)));
    memset(ctx, 0, sizeof(*ctx));
}
