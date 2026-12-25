/*
 * host - look up host names and addresses
 *
 *   host name | address ...
 *
 * Uses the resolver of the libc: /etc/hosts first, then the DNS.
 */
#include "netutil.h"

static int lookup(const char *what)
{
    struct hostent *h;
    struct in_addr a;

    if (inet_pton(AF_INET, what, &a) == 1) {
        h = gethostbyaddr(&a, sizeof(a), AF_INET);
        if (h != NULL)
            printf("%s is %s\n", what, h->h_name);
    } else {
        h = gethostbyname(what);
        if (h != NULL && strcasecmp(h->h_name, what) != 0)
            printf("%s is an alias for %s\n", what, h->h_name);
        for (int i = 0; h != NULL && h->h_addr_list[i] != NULL; i++) {
            memcpy(&a, h->h_addr_list[i], sizeof(a));
            printf("%s has address %s\n", h->h_name, inet_ntoa(a));
        }
    }
    if (h == NULL)
        warnx("%s: %s", what, hstrerror(h_errno));
    return h == NULL;
}

int main(int argc, char **argv)
{
    int status = 0;

    if (argc < 2 || argv[1][0] == '-') {
        fprintf(stderr, "Usage: host name | address ...\n");
        return 2;
    }
    for (int i = 1; i < argc; i++)
        status |= lookup(argv[i]);
    return status;
}
