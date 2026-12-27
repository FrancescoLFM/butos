#ifndef _ARPA_NAMESER_H
#define _ARPA_NAMESER_H

/* The DNS protocol, for the users of res_query */

#include <features.h>

#define NS_PACKETSZ     512
#define NS_MAXDNAME     1025
#define NS_HFIXEDSZ     12
#define NS_QFIXEDSZ     4
#define NS_RRFIXEDSZ    10
#define PACKETSZ        NS_PACKETSZ
#define MAXDNAME        NS_MAXDNAME
#define HFIXEDSZ        NS_HFIXEDSZ
#define QFIXEDSZ        NS_QFIXEDSZ
#define RRFIXEDSZ       NS_RRFIXEDSZ

#define QUERY           0
#define C_IN            1
#define C_ANY           255
#define ns_c_in         C_IN
#define T_A             1
#define T_NS            2
#define T_CNAME         5
#define T_SOA           6
#define T_PTR           12
#define T_MX            15
#define T_TXT           16
#define T_AAAA          28
#define T_SRV           33
#define T_ANY           255

typedef struct {
    unsigned id : 16;
    unsigned rd : 1, tc : 1, aa : 1, opcode : 4, qr : 1;
    unsigned rcode : 4, cd : 1, ad : 1, unused : 1, ra : 1;
    unsigned qdcount : 16;
    unsigned ancount : 16;
    unsigned nscount : 16;
    unsigned arcount : 16;
} HEADER;

#define GETSHORT(s, cp) do { \
        const unsigned char *__p = (const unsigned char *) (cp); \
        (s) = (unsigned short) (__p[0] << 8 | __p[1]); \
        (cp) += 2; \
    } while (0)
#define GETLONG(l, cp) do { \
        const unsigned char *__p = (const unsigned char *) (cp); \
        (l) = (unsigned long) __p[0] << 24 | (unsigned long) __p[1] << 16 | (unsigned long) __p[2] << 8 | __p[3]; \
        (cp) += 4; \
    } while (0)

#endif
