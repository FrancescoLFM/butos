#ifndef LIBS_CHACHA20_H
#define LIBS_CHACHA20_H

#include <include/def.h>

#define CHACHA20_KEY    32
#define CHACHA20_BLOCK  64

/* Block number `counter` of the key stream of ChaCha20 (RFC 8439), nonce 0 */
void chacha20_block(const uint8_t key[CHACHA20_KEY], uint32_t counter, uint8_t out[CHACHA20_BLOCK]);

#endif
