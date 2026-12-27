#ifndef LIBC_SHA2_H
#define LIBC_SHA2_H

#include <stddef.h>
#include <stdint.h>

/* SHA-256 and SHA-512 behind the same interface, for crypt() */

struct __sha2 {
    int is512;
    union {
        uint32_t w32[8];
        uint64_t w64[8];
    } h;
    uint64_t len;               /* bytes so far */
    unsigned char buf[128];
};

void __sha2_init(struct __sha2 *s, int is512);
void __sha2_update(struct __sha2 *s, const void *data, size_t n);
/* Writes 32 or 64 bytes */
void __sha2_final(struct __sha2 *s, unsigned char *out);

#endif
