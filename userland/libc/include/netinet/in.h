#ifndef _NETINET_IN_H
#define _NETINET_IN_H

#include <features.h>
#include <stdint.h>
#include <endian.h>
#include <sys/socket.h>
#include <butos/in.h>

__BEGIN_DECLS

typedef uint32_t in_addr_t;
typedef uint16_t in_port_t;

#define INET_ADDRSTRLEN     16

uint16_t htons(uint16_t);
uint16_t ntohs(uint16_t);
uint32_t htonl(uint32_t);
uint32_t ntohl(uint32_t);

/* Host byte order */
#define IN_CLASSA(a)        (((a) & 0x80000000u) == 0)
#define IN_CLASSB(a)        (((a) & 0xC0000000u) == 0x80000000u)
#define IN_CLASSC(a)        (((a) & 0xE0000000u) == 0xC0000000u)
#define IN_MULTICAST(a)     (((a) & 0xF0000000u) == 0xE0000000u)

__END_DECLS

#endif
