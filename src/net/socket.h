#ifndef NET_SOCKET_H
#define NET_SOCKET_H

#include <include/def.h>
#include <fs/file.h>
#include <proc/sched.h>
#include <butos/socket.h>

/*
 * Socket layer: the part common to every address family. A socket is the
 * priv of an open file (S_IFSOCK) and forwards its operations to the
 * protocol through sock_ops. Like file_ops, these only see kernel buffers
 * and addresses: sys/sys_net.c copies from and to user memory.
 *
 * Blocking operations check their condition in a loop around sock_wait().
 * State changed by interrupt handlers (AF_INET) is only touched with
 * interrupts disabled, so that a wakeup can't be lost.
 */

/* Largest datagram, and largest step of a stream transfer */
#define SOCK_DGRAM_MAX  65535
#define SOCK_CHUNK      (64 * 1024)
/* Default limit of the data queued on a datagram socket (SO_RCVBUF) */
#define SOCK_RCVBUF     (128 * 1024)

/* struct socket options */
#define SOPT_REUSEADDR  1
#define SOPT_BROADCAST  2
#define SOPT_KEEPALIVE  4
#define SOPT_LINGER0    8       /* SO_LINGER with a zero timeout: close resets */

struct socket;
struct fdlist;

struct sock_ops {
    /* The protocol part of a new socket (so->pcb) */
    int (*create)(struct socket *so);
    int (*bind)(struct socket *so, const struct sockaddr *addr, size_t len);
    int (*connect)(struct socket *so, const struct sockaddr *addr, size_t len, int flags);
    int (*listen)(struct socket *so, int backlog);
    int (*accept)(struct socket *so, struct socket **out, int flags);
    int (*pair)(struct socket *a, struct socket *b);
    /* Local (peer = 0) or remote name into *ss, returns its length or -errno */
    int (*getname)(struct socket *so, struct sockaddr_storage *ss, int peer);
    /* addr is NULL when the caller gave none. Streams may send less than n when
       interrupted, datagrams are all or nothing. fds: open files to send along, NULL if
       there are none (always, but for AF_UNIX); *fds becomes NULL once they are taken */
    ssize_t (*send)(struct socket *so, const void *buf, size_t n, int flags,
                    const struct sockaddr *addr, size_t len, struct fdlist **fds);
    /* Fills *from / *fromlen (0 if there is no sender name) and adds MSG_TRUNC to *msg_flags;
       *fds: the open files that came with the data, for the caller to free */
    ssize_t (*recv)(struct socket *so, void *buf, size_t n, int flags,
                    struct sockaddr_storage *from, size_t *fromlen, int *msg_flags, struct fdlist **fds);
    int (*poll)(struct socket *so);
    int (*shutdown)(struct socket *so, int how);
    /* Levels other than SOL_SOCKET (NULL: no such option) */
    int (*setsockopt)(struct socket *so, int level, int name, const void *val, size_t len);
    int (*getsockopt)(struct socket *so, int level, int name, void *val, size_t *len);
    /* arg is a user pointer */
    int (*ioctl)(struct socket *so, unsigned long request, unsigned long arg);
    /* Last reference dropped: frees the pcb, the socket is freed by the caller */
    void (*close)(struct socket *so);
};

struct socket {
    int domain, type, protocol;
    const struct sock_ops *ops;
    void *pcb;
    struct file *file;          /* open file it is behind, NULL before accept */
    int err;                    /* pending asynchronous error (positive errno) */
    unsigned options;           /* SOPT_* */
    int bound_if;               /* SO_BINDTODEVICE: interface index, 0 if none */
    int ttl;                    /* IP_TTL */
    size_t rcvbuf;              /* datagram sockets */
    uint32_t rcvtimeo, sndtimeo;    /* ticks, 0: forever */
    struct wait_queue wait;     /* readers, writers, accept, connect */
};

/* New socket without a file */
int sock_create(int domain, int type, int protocol, struct socket **out);
/* Socket of an already known protocol, without calling create (accepted connections) */
struct socket *sock_alloc(int domain, int type, int protocol, const struct sock_ops *ops);
void sock_free(struct socket *so);
/* Open file for so (owned by it from now on), flags: SOCK_NONBLOCK */
struct file *sock_file(struct socket *so, int flags);
/* Socket behind an open file, NULL if it isn't one */
struct socket *sock_of(struct file *f);

/* Transfers with the MSG_* flags; raises SIGPIPE */
ssize_t sock_send(struct socket *so, const void *buf, size_t n, int flags,
                  const struct sockaddr *addr, size_t len, struct fdlist **fds);
/* The last four may be NULL: what the caller doesn't want is dropped */
ssize_t sock_recv(struct socket *so, void *buf, size_t n, int flags,
                  struct sockaddr_storage *from, size_t *fromlen, int *msg_flags, struct fdlist **fds);
int sock_setsockopt(struct socket *so, int level, int name, const void *val, size_t len);
int sock_getsockopt(struct socket *so, int level, int name, void *val, size_t *len);

/* Something changed: wakes the processes blocked on so and in poll */
void sock_wake(struct socket *so);
/*
 * Sleeps until sock_wake: 0 to check the condition again, -EAGAIN if flags has
 * MSG_DONTWAIT or timeo ticks (0: no limit) have passed since start,
 * -ERESTARTSYS (-EINTR with a timeout) on a signal.
 */
int sock_wait(struct socket *so, int flags, uint32_t start, uint32_t timeo);
/* Takes the pending error: 0 or -errno */
int sock_error(struct socket *so);

extern const struct sock_ops unix_stream_ops, unix_dgram_ops;

#endif
