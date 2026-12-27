/* Socket system calls */

#include <sys/socket.h>
#include "../internal/syscall.h"

int socket(int domain, int type, int protocol)
{
    return __sc3(SYS_socket, domain, type, protocol);
}

int socketpair(int domain, int type, int protocol, int fds[2])
{
    return __sc4(SYS_socketpair, domain, type, protocol, fds);
}

int bind(int fd, const struct sockaddr *addr, socklen_t len)
{
    return __sc3(SYS_bind, fd, addr, len);
}

int connect(int fd, const struct sockaddr *addr, socklen_t len)
{
    return __sc3(SYS_connect, fd, addr, len);
}

int listen(int fd, int backlog)
{
    return __sc2(SYS_listen, fd, backlog);
}

int accept4(int fd, struct sockaddr *restrict addr, socklen_t *restrict len, int flags)
{
    return __sc4(SYS_accept, fd, addr, len, flags);
}

int accept(int fd, struct sockaddr *restrict addr, socklen_t *restrict len)
{
    return accept4(fd, addr, len, 0);
}

int getsockname(int fd, struct sockaddr *restrict addr, socklen_t *restrict len)
{
    return __sc3(SYS_getsockname, fd, addr, len);
}

int getpeername(int fd, struct sockaddr *restrict addr, socklen_t *restrict len)
{
    return __sc3(SYS_getpeername, fd, addr, len);
}

ssize_t sendto(int fd, const void *buf, size_t n, int flags, const struct sockaddr *addr, socklen_t len)
{
    return __sysret(__syscall6(SYS_sendto, fd, (long) buf, (long) n, flags, (long) addr, (long) len));
}

ssize_t send(int fd, const void *buf, size_t n, int flags)
{
    return sendto(fd, buf, n, flags, NULL, 0);
}

ssize_t recvfrom(int fd, void *restrict buf, size_t n, int flags, struct sockaddr *restrict addr,
                 socklen_t *restrict len)
{
    return __sysret(__syscall6(SYS_recvfrom, fd, (long) buf, (long) n, flags, (long) addr, (long) len));
}

ssize_t recv(int fd, void *buf, size_t n, int flags)
{
    return recvfrom(fd, buf, n, flags, NULL, NULL);
}

ssize_t sendmsg(int fd, const struct msghdr *msg, int flags)
{
    return __sc3(SYS_sendmsg, fd, msg, flags);
}

ssize_t recvmsg(int fd, struct msghdr *msg, int flags)
{
    return __sc3(SYS_recvmsg, fd, msg, flags);
}

int shutdown(int fd, int how)
{
    return __sc2(SYS_shutdown, fd, how);
}

int setsockopt(int fd, int level, int name, const void *val, socklen_t len)
{
    return __sc5(SYS_setsockopt, fd, level, name, val, len);
}

int getsockopt(int fd, int level, int name, void *restrict val, socklen_t *restrict len)
{
    return __sc5(SYS_getsockopt, fd, level, name, val, len);
}

int getpeereid(int fd, uid_t *uid, gid_t *gid)
{
    struct ucred cr;
    socklen_t len = sizeof cr;

    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cr, &len) < 0)
        return -1;
    *uid = cr.uid;
    *gid = cr.gid;
    return 0;
}
