#ifndef LIBS_BLAKE2S_H
#define LIBS_BLAKE2S_H

#include <include/def.h>

#define BLAKE2S_SIZE    32
#define BLAKE2S_BLOCK   64

/* BLAKE2s-256 without a key (RFC 7693) */
struct blake2s {
    uint32_t h[8];
    uint64_t total;
    uint8_t buf[BLAKE2S_BLOCK];
    size_t len;
};

void blake2s_init(struct blake2s *s);
void blake2s_update(struct blake2s *s, const void *data, size_t n);
void blake2s_final(struct blake2s *s, uint8_t out[BLAKE2S_SIZE]);

#endif
