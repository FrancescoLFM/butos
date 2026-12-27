/* Hosts, services and protocols: getaddrinfo, getnameinfo and the older interfaces */

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../internal/lock.h"
#include "resolv.h"

int h_errno;

/* ---- services and protocols ---- */

#define ALIASES_MAX 8

/* Line of /etc/services with this name (or port, if name is NULL) and protocol */
static struct servent *find_service(const char *name, int port, const char *proto)
{
    static char line[256], *aliases[ALIASES_MAX + 1];
    static struct servent s;
    FILE *f = fopen("/etc/services", "r");
    char *save, *num, *word;
    int n, match, found = 0;

    if (!f)
        return NULL;
    while (!found && fgets(line, sizeof line, f)) {
        line[strcspn(line, "#\n")] = '\0';
        s.s_name = strtok_r(line, " \t", &save);
        num = strtok_r(NULL, " \t", &save);
        if (!s.s_name || !num || !(s.s_proto = strchr(num, '/')))
            continue;
        *s.s_proto++ = '\0';
        s.s_port = htons((uint16_t) atoi(num));
        match = name ? !strcmp(s.s_name, name) : s.s_port == port;
        for (n = 0; n < ALIASES_MAX && (word = strtok_r(NULL, " \t", &save)) != NULL; n++) {
            aliases[n] = word;
            if (name && !strcmp(word, name))
                match = 1;
        }
        aliases[n] = NULL;
        s.s_aliases = aliases;
        found = match && (!proto || !strcmp(proto, s.s_proto));
    }
    fclose(f);
    return found ? &s : NULL;
}

struct servent *getservbyname(const char *name, const char *proto)
{
    return find_service(name, 0, proto);
}

struct servent *getservbyport(int port, const char *proto)
{
    return find_service(NULL, port, proto);
}

static char *no_aliases[] = { NULL };
static struct protoent protocols[] = {
    { "ip", no_aliases, IPPROTO_IP },
    { "icmp", no_aliases, IPPROTO_ICMP },
    { "tcp", no_aliases, IPPROTO_TCP },
    { "udp", no_aliases, IPPROTO_UDP },
};
#define NPROTOCOLS (sizeof protocols / sizeof protocols[0])

struct protoent *getprotobyname(const char *name)
{
    for (size_t i = 0; i < NPROTOCOLS; i++)
        if (!strcmp(protocols[i].p_name, name))
            return &protocols[i];
    return NULL;
}

struct protoent *getprotobynumber(int proto)
{
    for (size_t i = 0; i < NPROTOCOLS; i++)
        if (protocols[i].p_proto == proto)
            return &protocols[i];
    return NULL;
}

/* ---- getaddrinfo ---- */

static const struct { int type, proto; const char *name; } types[] = {
    { SOCK_STREAM, IPPROTO_TCP, "tcp" },
    { SOCK_DGRAM, IPPROTO_UDP, "udp" },
    { SOCK_RAW, 0, NULL },
};
#define NTYPES (sizeof types / sizeof types[0])

/* Port of a service (network order) for one of the types above ("": any): -1 if it has none */
/* getservbyname returns the same structure every time, but getaddrinfo must work in many threads */
static volatile int services_lock;

static int service_port(const char *service, const char *proto, int flags)
{
    struct servent *s;
    char *end;
    long v;

    if (!service)
        return 0;
    if (isdigit((unsigned char) *service)) {
        v = strtol(service, &end, 10);
        if (!*end)
            return v <= 65535 ? htons((uint16_t) v) : -1;
    }
    if ((flags & AI_NUMERICSERV) || !proto)
        return -1;
    LOCK(&services_lock);
    s = getservbyname(service, *proto ? proto : NULL);
    v = s ? s->s_port : -1;
    UNLOCK(&services_lock);
    return (int) v;
}

int getaddrinfo(const char *restrict node, const char *restrict service, const struct addrinfo *restrict hints,
                struct addrinfo **restrict res)
{
    static const struct addrinfo none;
    struct addrinfo *head = NULL, **tail = &head;
    struct in_addr addrs[__ADDRS_MAX];
    char canon[__NAME_SIZE] = "";
    int naddrs = 1, type_ok = 0;

    if (!hints)
        hints = &none;
    if (hints->ai_flags & ~(AI_PASSIVE | AI_CANONNAME | AI_NUMERICHOST | AI_V4MAPPED | AI_ALL | AI_ADDRCONFIG |
                            AI_NUMERICSERV) || ((hints->ai_flags & AI_CANONNAME) && !node))
        return EAI_BADFLAGS;
    if (hints->ai_family != AF_UNSPEC && hints->ai_family != AF_INET)
        return EAI_FAMILY;
    if (!node && !service)
        return EAI_NONAME;
    if (!node) {
        addrs[0].s_addr = htonl(hints->ai_flags & AI_PASSIVE ? INADDR_ANY : INADDR_LOOPBACK);
    } else if (inet_aton(node, &addrs[0]) && !strpbrk(node, " \t\n\v\f\r")) {
        strlcpy(canon, node, sizeof canon);
    } else {
        if (hints->ai_flags & AI_NUMERICHOST)
            return EAI_NONAME;
        /* Don't bother the DNS for a service that doesn't exist */
        if (service && !isdigit((unsigned char) *service) && service_port(service, "", 0) < 0)
            return EAI_SERVICE;
        naddrs = __name_to_addrs(node, addrs, __ADDRS_MAX, canon);
        if (naddrs < 0)
            return naddrs;
    }

    for (int i = 0; i < naddrs; i++)
        for (size_t t = 0; t < NTYPES; t++) {
            struct { struct addrinfo ai; struct sockaddr_in sin; } *r;
            int port;

            if (hints->ai_socktype && hints->ai_socktype != types[t].type)
                continue;
            if (hints->ai_protocol && types[t].proto && hints->ai_protocol != types[t].proto)
                continue;
            if (types[t].type == SOCK_RAW && !hints->ai_socktype && service)
                continue;
            type_ok = 1;
            port = service_port(service, types[t].name, hints->ai_flags);
            if (port < 0)
                continue;
            r = calloc(1, sizeof *r);
            if (!r)
                goto no_memory;
            r->ai.ai_family = AF_INET;
            r->ai.ai_socktype = types[t].type;
            r->ai.ai_protocol = types[t].proto ? types[t].proto : hints->ai_protocol;
            r->ai.ai_addrlen = sizeof r->sin;
            r->ai.ai_addr = (struct sockaddr *) &r->sin;
            r->sin.sin_family = AF_INET;
            r->sin.sin_port = (in_port_t) port;
            r->sin.sin_addr = addrs[i];
            *tail = &r->ai;
            tail = &r->ai.ai_next;
        }
    if (!head)
        return type_ok ? EAI_SERVICE : EAI_SOCKTYPE;
    if (hints->ai_flags & AI_CANONNAME) {
        head->ai_canonname = strdup(canon);
        if (!head->ai_canonname)
            goto no_memory;
    }
    *res = head;
    return 0;
no_memory:
    freeaddrinfo(head);
    return EAI_MEMORY;
}

void freeaddrinfo(struct addrinfo *ai)
{
    while (ai) {
        struct addrinfo *next = ai->ai_next;

        free(ai->ai_canonname);
        free(ai);
        ai = next;
    }
}

int getnameinfo(const struct sockaddr *restrict sa, socklen_t len, char *restrict host, socklen_t hostlen,
                char *restrict serv, socklen_t servlen, int flags)
{
    const struct sockaddr_in *sin = (const struct sockaddr_in *) sa;
    char name[__NAME_SIZE], port[8];
    const char *text;
    struct servent *s;
    int err;

    if (len < sizeof *sin || sa->sa_family != AF_INET)
        return EAI_FAMILY;
    if ((!host || !hostlen) && (!serv || !servlen))
        return EAI_NONAME;
    if (host && hostlen) {
        err = flags & NI_NUMERICHOST ? EAI_NONAME : __addr_to_name(sin->sin_addr, name);
        if (err) {
            if (flags & NI_NAMEREQD)
                return err;
            inet_ntop(AF_INET, &sin->sin_addr, name, sizeof name);
        }
        if (strlcpy(host, name, hostlen) >= hostlen)
            return EAI_OVERFLOW;
    }
    if (serv && servlen) {
        snprintf(port, sizeof port, "%d", ntohs(sin->sin_port));
        text = port;
        if (!(flags & NI_NUMERICSERV)) {
            LOCK(&services_lock);
            s = getservbyport(sin->sin_port, flags & NI_DGRAM ? "udp" : "tcp");
            if (s && strlcpy(name, s->s_name, sizeof name) < sizeof name)
                text = name;
            UNLOCK(&services_lock);
        }
        if (strlcpy(serv, text, servlen) >= servlen)
            return EAI_OVERFLOW;
    }
    return 0;
}

const char *gai_strerror(int err)
{
    switch (err) {
    case 0:             return "Success";
    case EAI_BADFLAGS:  return "Bad value for ai_flags";
    case EAI_NONAME:    return "Name or service not known";
    case EAI_AGAIN:     return "Temporary failure in name resolution";
    case EAI_FAIL:      return "Non-recoverable failure in name resolution";
    case EAI_NODATA:    return "No address associated with hostname";
    case EAI_FAMILY:    return "ai_family not supported";
    case EAI_SOCKTYPE:  return "ai_socktype not supported";
    case EAI_SERVICE:   return "Service not supported for socket type";
    case EAI_MEMORY:    return "Memory allocation failure";
    case EAI_SYSTEM:    return "System error";
    case EAI_OVERFLOW:  return "Argument buffer overflow";
    default:            return "Unknown error";
    }
}

/* ---- gethostby* ---- */

static struct hostent *make_host(const char *name, const struct in_addr *from, int n)
{
    static struct in_addr addrs[__ADDRS_MAX];
    static char *list[__ADDRS_MAX + 1], text[__NAME_SIZE];
    static struct hostent h;

    for (int i = 0; i < n; i++) {
        addrs[i] = from[i];
        list[i] = (char *) &addrs[i];
    }
    list[n] = NULL;
    strlcpy(text, name, sizeof text);
    h.h_name = text;
    h.h_aliases = no_aliases;
    h.h_addrtype = AF_INET;
    h.h_length = sizeof(struct in_addr);
    h.h_addr_list = list;
    return &h;
}

static struct hostent *host_error(int err)
{
    h_errno = err == EAI_NONAME ? HOST_NOT_FOUND : err == EAI_NODATA ? NO_DATA :
              err == EAI_AGAIN ? TRY_AGAIN : NO_RECOVERY;
    return NULL;
}

struct hostent *gethostbyname(const char *name)
{
    struct in_addr addrs[__ADDRS_MAX];
    char canon[__NAME_SIZE];
    int n;

    if (inet_aton(name, &addrs[0]) && !strpbrk(name, " \t\n\v\f\r"))
        return make_host(name, addrs, 1);
    n = __name_to_addrs(name, addrs, __ADDRS_MAX, canon);
    return n < 0 ? host_error(n) : make_host(canon, addrs, n);
}

struct hostent *gethostbyname2(const char *name, int family)
{
    return family == AF_INET ? gethostbyname(name) : host_error(EAI_NODATA);
}

struct hostent *gethostbyaddr(const void *addr, socklen_t len, int family)
{
    char name[__NAME_SIZE];
    struct in_addr a;
    int err;

    if (family != AF_INET || len != sizeof a)
        return host_error(EAI_FAIL);
    memcpy(&a, addr, sizeof a);
    err = __addr_to_name(a, name);
    return err ? host_error(err) : make_host(name, &a, 1);
}

const char *hstrerror(int err)
{
    switch (err) {
    case 0:              return "Resolver Error 0 (no error)";
    case HOST_NOT_FOUND: return "Unknown host";
    case TRY_AGAIN:      return "Host name lookup failure";
    case NO_RECOVERY:    return "Unknown server error";
    case NO_DATA:        return "No address associated with name";
    default:             return "Unknown resolver error";
    }
}

void herror(const char *s)
{
    fprintf(stderr, "%s%s%s\n", s && *s ? s : "", s && *s ? ": " : "", hstrerror(h_errno));
}
