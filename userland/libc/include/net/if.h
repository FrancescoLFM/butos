#ifndef _NET_IF_H
#define _NET_IF_H

#include <features.h>
#include <sys/socket.h>
#include <butos/netif.h>

__BEGIN_DECLS

#define IF_NAMESIZE IFNAMSIZ

struct if_nameindex {
    unsigned int if_index;
    char *if_name;
};

unsigned int if_nametoindex(const char *);
char *if_indextoname(unsigned int, char *);
struct if_nameindex *if_nameindex(void);
void if_freenameindex(struct if_nameindex *);

__END_DECLS

#endif
