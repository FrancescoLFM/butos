#ifndef _ENDIAN_H
#define _ENDIAN_H

#include <stdint.h>

#define __LITTLE_ENDIAN 1234
#define __BIG_ENDIAN    4321
#define __PDP_ENDIAN    3412
#define __BYTE_ORDER    __LITTLE_ENDIAN
#define LITTLE_ENDIAN   __LITTLE_ENDIAN
#define BIG_ENDIAN      __BIG_ENDIAN
#define PDP_ENDIAN      __PDP_ENDIAN
#define BYTE_ORDER      __BYTE_ORDER

#define __bswap16(x) ((uint16_t) ((((uint16_t) (x)) >> 8) | (((uint16_t) (x)) << 8)))
#define __bswap32(x) ((uint32_t) ((((uint32_t) (x)) >> 24) | ((((uint32_t) (x)) >> 8) & 0xff00) | \
                     ((((uint32_t) (x)) << 8) & 0xff0000) | (((uint32_t) (x)) << 24)))
#define __bswap64(x) ((((uint64_t) __bswap32((uint32_t) (x))) << 32) | \
                     (uint64_t) __bswap32((uint32_t) (((uint64_t) (x)) >> 32)))

#define htobe16(x) __bswap16(x)
#define be16toh(x) __bswap16(x)
#define htole16(x) (uint16_t) (x)
#define le16toh(x) (uint16_t) (x)
#define htobe32(x) __bswap32(x)
#define be32toh(x) __bswap32(x)
#define htole32(x) (uint32_t) (x)
#define le32toh(x) (uint32_t) (x)
#define htobe64(x) __bswap64(x)
#define be64toh(x) __bswap64(x)
#define htole64(x) (uint64_t) (x)
#define le64toh(x) (uint64_t) (x)

#endif
