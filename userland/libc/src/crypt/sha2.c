/* SHA-2 (FIPS 180-4) */

#include <string.h>
#include "sha2.h"

/* The constants of SHA-256 are the high halves of these */
static const uint64_t K[80] = {
    0x428a2f98d728ae22ull, 0x7137449123ef65cdull, 0xb5c0fbcfec4d3b2full, 0xe9b5dba58189dbbcull,
    0x3956c25bf348b538ull, 0x59f111f1b605d019ull, 0x923f82a4af194f9bull, 0xab1c5ed5da6d8118ull,
    0xd807aa98a3030242ull, 0x12835b0145706fbeull, 0x243185be4ee4b28cull, 0x550c7dc3d5ffb4e2ull,
    0x72be5d74f27b896full, 0x80deb1fe3b1696b1ull, 0x9bdc06a725c71235ull, 0xc19bf174cf692694ull,
    0xe49b69c19ef14ad2ull, 0xefbe4786384f25e3ull, 0x0fc19dc68b8cd5b5ull, 0x240ca1cc77ac9c65ull,
    0x2de92c6f592b0275ull, 0x4a7484aa6ea6e483ull, 0x5cb0a9dcbd41fbd4ull, 0x76f988da831153b5ull,
    0x983e5152ee66dfabull, 0xa831c66d2db43210ull, 0xb00327c898fb213full, 0xbf597fc7beef0ee4ull,
    0xc6e00bf33da88fc2ull, 0xd5a79147930aa725ull, 0x06ca6351e003826full, 0x142929670a0e6e70ull,
    0x27b70a8546d22ffcull, 0x2e1b21385c26c926ull, 0x4d2c6dfc5ac42aedull, 0x53380d139d95b3dfull,
    0x650a73548baf63deull, 0x766a0abb3c77b2a8ull, 0x81c2c92e47edaee6ull, 0x92722c851482353bull,
    0xa2bfe8a14cf10364ull, 0xa81a664bbc423001ull, 0xc24b8b70d0f89791ull, 0xc76c51a30654be30ull,
    0xd192e819d6ef5218ull, 0xd69906245565a910ull, 0xf40e35855771202aull, 0x106aa07032bbd1b8ull,
    0x19a4c116b8d2d0c8ull, 0x1e376c085141ab53ull, 0x2748774cdf8eeb99ull, 0x34b0bcb5e19b48a8ull,
    0x391c0cb3c5c95a63ull, 0x4ed8aa4ae3418acbull, 0x5b9cca4f7763e373ull, 0x682e6ff3d6b2b8a3ull,
    0x748f82ee5defb2fcull, 0x78a5636f43172f60ull, 0x84c87814a1f0ab72ull, 0x8cc702081a6439ecull,
    0x90befffa23631e28ull, 0xa4506cebde82bde9ull, 0xbef9a3f7b2c67915ull, 0xc67178f2e372532bull,
    0xca273eceea26619cull, 0xd186b8c721c0c207ull, 0xeada7dd6cde0eb1eull, 0xf57d4f7fee6ed178ull,
    0x06f067aa72176fbaull, 0x0a637dc5a2c898a6ull, 0x113f9804bef90daeull, 0x1b710b35131c471bull,
    0x28db77f523047d84ull, 0x32caab7b40c72493ull, 0x3c9ebe0a15c9bebcull, 0x431d67c49c100d4cull,
    0x4cc5d4becb3e42b6ull, 0x597f299cfc657e2aull, 0x5fcb6fab3ad6faecull, 0x6c44198c4a475817ull,
};

static const uint32_t H256[8] = {
    0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
};

static const uint64_t H512[8] = {
    0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull, 0xa54ff53a5f1d36f1ull,
    0x510e527fade682d1ull, 0x9b05688c2b3e6c1full, 0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull,
};

#define ROR32(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
#define ROR64(x, n) (((x) >> (n)) | ((x) << (64 - (n))))
#define CH(x, y, z)  (((x) & (y)) ^ (~(x) & (z)))
#define MAJ(x, y, z) (((x) & (y)) ^ ((x) & (z)) ^ ((y) & (z)))

#define BLOCK(name, word, bytes, rounds, ROR, KT, A1, A2, A3, E1, E2, E3, R1, R2, S1, Q1, Q2, S2)      \
static void name(word *h, const unsigned char *p)                                                      \
{                                                                                                      \
    word w[rounds], v[8], t1, t2;                                                                      \
    int i, j;                                                                                          \
                                                                                                       \
    for (i = 0; i < 16; i++) {                                                                         \
        w[i] = 0;                                                                                      \
        for (j = 0; j < bytes; j++)                                                                    \
            w[i] = (word) (w[i] << 8) | *p++;                                                          \
    }                                                                                                  \
    for (; i < rounds; i++)                                                                            \
        w[i] = w[i - 16] + (ROR(w[i - 15], R1) ^ ROR(w[i - 15], R2) ^ (w[i - 15] >> S1)) +             \
               w[i - 7] + (ROR(w[i - 2], Q1) ^ ROR(w[i - 2], Q2) ^ (w[i - 2] >> S2));                  \
    memcpy(v, h, sizeof v);                                                                            \
    for (i = 0; i < rounds; i++) {                                                                     \
        t1 = v[7] + (ROR(v[4], E1) ^ ROR(v[4], E2) ^ ROR(v[4], E3)) + CH(v[4], v[5], v[6]) + KT(i) + w[i]; \
        t2 = (ROR(v[0], A1) ^ ROR(v[0], A2) ^ ROR(v[0], A3)) + MAJ(v[0], v[1], v[2]);                  \
        memmove(v + 1, v, 7 * sizeof v[0]);                                                            \
        v[4] += t1;                                                                                    \
        v[0] = t1 + t2;                                                                                \
    }                                                                                                  \
    for (i = 0; i < 8; i++)                                                                            \
        h[i] += v[i];                                                                                  \
}

#define K32(i) ((uint32_t) (K[i] >> 32))
#define K64(i) (K[i])

BLOCK(block256, uint32_t, 4, 64, ROR32, K32, 2, 13, 22, 6, 11, 25, 7, 18, 3, 17, 19, 10)
BLOCK(block512, uint64_t, 8, 80, ROR64, K64, 28, 34, 39, 14, 18, 41, 1, 8, 7, 19, 61, 6)

static size_t block_size(const struct __sha2 *s)
{
    return s->is512 ? 128 : 64;
}

static void block(struct __sha2 *s, const unsigned char *p)
{
    if (s->is512)
        block512(s->h.w64, p);
    else
        block256(s->h.w32, p);
}

void __sha2_init(struct __sha2 *s, int is512)
{
    s->is512 = is512;
    s->len = 0;
    if (is512)
        memcpy(s->h.w64, H512, sizeof H512);
    else
        memcpy(s->h.w32, H256, sizeof H256);
}

void __sha2_update(struct __sha2 *s, const void *data, size_t n)
{
    const unsigned char *p = data;
    size_t bs = block_size(s), have = (size_t) (s->len & (bs - 1));

    s->len += n;
    if (have) {
        size_t c = bs - have < n ? bs - have : n;

        memcpy(s->buf + have, p, c);
        p += c;
        n -= c;
        if (have + c < bs)
            return;
        block(s, s->buf);
    }
    for (; n >= bs; p += bs, n -= bs)
        block(s, p);
    memcpy(s->buf, p, n);
}

void __sha2_final(struct __sha2 *s, unsigned char *out)
{
    size_t bs = block_size(s), have = (size_t) (s->len & (bs - 1)), i;
    uint64_t bits = s->len * 8;

    s->buf[have++] = 0x80;
    if (have > bs - bs / 8) {
        memset(s->buf + have, 0, bs - have);
        block(s, s->buf);
        have = 0;
    }
    memset(s->buf + have, 0, bs - have);
    for (i = 0; i < 8; i++)
        s->buf[bs - 1 - i] = (unsigned char) (bits >> (8 * i));
    block(s, s->buf);
    for (i = 0; i < bs / 2; i++)
        out[i] = s->is512 ? (unsigned char) (s->h.w64[i / 8] >> (56 - 8 * (i % 8)))
                          : (unsigned char) (s->h.w32[i / 4] >> (24 - 8 * (i % 4)));
}
