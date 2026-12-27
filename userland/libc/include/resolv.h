#ifndef _RESOLV_H
#define _RESOLV_H

#include <arpa/nameser.h>
#include <features.h>
#include <netinet/in.h>

#define MAXNS           3
#define _PATH_RESCONF   "/etc/resolv.conf"

__BEGIN_DECLS

int res_init(void);
/* Asks a server of /etc/resolv.conf (class IN only): length of the answer, or -1 and h_errno */
int res_query(const char *, int, int, unsigned char *, int);
int res_search(const char *, int, int, unsigned char *, int);
int dn_expand(const unsigned char *, const unsigned char *, const unsigned char *, char *, int);
int dn_skipname(const unsigned char *, const unsigned char *);

__END_DECLS

#endif
