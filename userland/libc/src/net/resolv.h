/* Name lookups shared by getaddrinfo and gethostby*: internal to the libc */
#ifndef _RESOLV_INTERNAL_H
#define _RESOLV_INTERNAL_H

#include <stddef.h>
#include <netinet/in.h>

#define __NAME_SIZE     256     /* a host name with its terminator */
#define __ADDRS_MAX     16

/* Addresses of a name, from /etc/hosts or the DNS: how many, or an EAI_* error.
   canon (of __NAME_SIZE bytes) gets the official name */
int __name_to_addrs(const char *name, struct in_addr *addrs, int max, char *canon);
/* Name of an address (__NAME_SIZE bytes): 0 or an EAI_* error */
int __addr_to_name(struct in_addr addr, char *name);

#endif
