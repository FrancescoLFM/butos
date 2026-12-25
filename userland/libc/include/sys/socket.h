#ifndef _SYS_SOCKET_H
#define _SYS_SOCKET_H

#include <features.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <butos/socket.h>

__BEGIN_DECLS

typedef __b_socklen_t   socklen_t;
typedef __b_sa_family_t sa_family_t;

#define PF_UNSPEC   AF_UNSPEC
#define PF_UNIX     AF_UNIX
#define PF_LOCAL    AF_LOCAL
#define PF_INET     AF_INET
#define PF_INET6    AF_INET6

int     socket(int, int, int);
int     socketpair(int, int, int, int [2]);
int     bind(int, const struct sockaddr *, socklen_t);
int     connect(int, const struct sockaddr *, socklen_t);
int     listen(int, int);
int     accept(int, struct sockaddr *__b_restrict, socklen_t *__b_restrict);
int     accept4(int, struct sockaddr *__b_restrict, socklen_t *__b_restrict, int);
int     getsockname(int, struct sockaddr *__b_restrict, socklen_t *__b_restrict);
int     getpeername(int, struct sockaddr *__b_restrict, socklen_t *__b_restrict);
ssize_t send(int, const void *, size_t, int);
ssize_t sendto(int, const void *, size_t, int, const struct sockaddr *, socklen_t);
ssize_t sendmsg(int, const struct msghdr *, int);
ssize_t recv(int, void *, size_t, int);
ssize_t recvfrom(int, void *__b_restrict, size_t, int, struct sockaddr *__b_restrict,
                 socklen_t *__b_restrict);
ssize_t recvmsg(int, struct msghdr *, int);
int     shutdown(int, int);
int     setsockopt(int, int, int, const void *, socklen_t);
int     getsockopt(int, int, int, void *__b_restrict, socklen_t *__b_restrict);

__END_DECLS

#endif
