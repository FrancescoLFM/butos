#ifndef NET_BYTEORDER_H
#define NET_BYTEORDER_H

#include <include/def.h>

#define htons(x)    ((uint16_t) __builtin_bswap16((uint16_t) (x)))
#define htonl(x)    ((uint32_t) __builtin_bswap32((uint32_t) (x)))
#define ntohs(x)    htons(x)
#define ntohl(x)    htonl(x)

#endif
