#ifndef _ARPA_INET_H
#define _ARPA_INET_H

#include <features.h>
#include <netinet/in.h>

__BEGIN_DECLS

int         inet_aton(const char *, struct in_addr *);
in_addr_t   inet_addr(const char *);
char       *inet_ntoa(struct in_addr);
/* AF_INET only */
int         inet_pton(int, const char *__b_restrict, void *__b_restrict);
const char *inet_ntop(int, const void *__b_restrict, char *__b_restrict, socklen_t);

__END_DECLS

#endif
