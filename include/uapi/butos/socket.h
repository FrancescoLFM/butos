#ifndef _BUTOS_SOCKET_H
#define _BUTOS_SOCKET_H

#include <butos/types.h>
#include <butos/poll.h>         /* struct iovec */

/* Sockets: constants and structures, same values as Linux i386 */

typedef unsigned short      __b_sa_family_t;
typedef unsigned int        __b_socklen_t;

/* Address families */
#define AF_UNSPEC       0
#define AF_UNIX         1
#define AF_LOCAL        AF_UNIX
#define AF_INET         2
#define AF_INET6        10      /* not implemented */

/* Types; the flags may be or'ed to the type in socket, socketpair, accept4 */
#define SOCK_STREAM     1
#define SOCK_DGRAM      2
#define SOCK_RAW        3
#define SOCK_SEQPACKET  5       /* not implemented */
#define SOCK_TYPE_MASK  0xF
#define SOCK_NONBLOCK   04000
#define SOCK_CLOEXEC    02000000

#define SOMAXCONN       128

/* send/recv flags */
#define MSG_OOB         0x01    /* not implemented */
#define MSG_PEEK        0x02
#define MSG_DONTROUTE   0x04    /* ignored */
#define MSG_CTRUNC      0x08
#define MSG_TRUNC       0x20
#define MSG_DONTWAIT    0x40
#define MSG_EOR         0x80    /* ignored */
#define MSG_WAITALL     0x100
#define MSG_NOSIGNAL    0x4000
#define MSG_CMSG_CLOEXEC 0x40000000 /* recvmsg: received descriptors close on exec */

/* shutdown */
#define SHUT_RD         0
#define SHUT_WR         1
#define SHUT_RDWR       2

/* Option levels and SOL_SOCKET options */
#define SOL_SOCKET      1
#define SO_DEBUG        1
#define SO_REUSEADDR    2
#define SO_TYPE         3
#define SO_ERROR        4
#define SO_DONTROUTE    5
#define SO_BROADCAST    6
#define SO_SNDBUF       7
#define SO_RCVBUF       8
#define SO_KEEPALIVE    9
#define SO_OOBINLINE    10
#define SO_LINGER       13
#define SO_REUSEPORT    15
#define SO_PEERCRED     17      /* struct ucred, AF_UNIX streams and pairs */
#define SO_RCVLOWAT     18
#define SO_SNDLOWAT     19
#define SO_RCVTIMEO     20      /* struct timeval */
#define SO_SNDTIMEO     21
#define SO_BINDTODEVICE 25      /* interface name */
#define SO_ACCEPTCONN   30
#define SO_PROTOCOL     38
#define SO_DOMAIN       39

/* Who called connect, listen or socketpair on the other side. Not connected: 0, -1, -1 */
struct ucred {
    __b_pid_t pid;
    __b_uid_t uid;              /* effective ids */
    __b_gid_t gid;
};

struct linger {
    int l_onoff;
    int l_linger;               /* seconds; only 0 (reset on close) is special */
};

struct sockaddr {
    __b_sa_family_t sa_family;
    char            sa_data[14];
};

struct sockaddr_storage {
    __b_sa_family_t ss_family;
    char            __ss_pad[126];
} __attribute__((aligned(4)));

/* sun_path starting with '\0': name in the abstract namespace (no file) */
struct sockaddr_un {
    __b_sa_family_t sun_family;
    char            sun_path[108];
};

struct msghdr {
    void           *msg_name;
    __b_socklen_t   msg_namelen;
    struct iovec   *msg_iov;
    unsigned long   msg_iovlen;
    void           *msg_control;    /* struct cmsghdr records, AF_UNIX only */
    unsigned long   msg_controllen;
    int             msg_flags;
};

/* Control messages: SOL_SOCKET / SCM_RIGHTS carries an array of descriptors */
struct cmsghdr {
    unsigned long   cmsg_len;       /* with this header, without the padding */
    int             cmsg_level;
    int             cmsg_type;
};

#define SCM_RIGHTS      1
#define SCM_MAX_FD      64          /* descriptors in one message */

#define CMSG_ALIGN(n)   (((n) + sizeof(long) - 1) & ~(sizeof(long) - 1))
#define CMSG_LEN(n)     (sizeof(struct cmsghdr) + (n))
#define CMSG_SPACE(n)   (CMSG_ALIGN(n) + sizeof(struct cmsghdr))
#define CMSG_DATA(c)    ((unsigned char *) ((struct cmsghdr *) (c) + 1))
#define CMSG_FIRSTHDR(m) \
    ((m)->msg_controllen >= sizeof(struct cmsghdr) ? (struct cmsghdr *) (m)->msg_control : (struct cmsghdr *) 0)
#define __CMSG_LEFT(m, c) \
    ((unsigned long) ((unsigned char *) (m)->msg_control + (m)->msg_controllen - (unsigned char *) (c)))
#define CMSG_NXTHDR(m, c) \
    ((c)->cmsg_len < sizeof(struct cmsghdr) || (c)->cmsg_len > __CMSG_LEFT(m, c) || \
     __CMSG_LEFT(m, c) < CMSG_ALIGN((c)->cmsg_len) + sizeof(struct cmsghdr) ? (struct cmsghdr *) 0 : \
     (struct cmsghdr *) ((unsigned char *) (c) + CMSG_ALIGN((c)->cmsg_len)))

#endif
