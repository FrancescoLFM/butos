/* Error and signal descriptions */

#include <string.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>

static const struct { int num; const char *msg; } errors[] = {
    { 0, "Success" },
    { EPERM, "Operation not permitted" },
    { ENOENT, "No such file or directory" },
    { ESRCH, "No such process" },
    { EINTR, "Interrupted system call" },
    { EIO, "Input/output error" },
    { ENXIO, "No such device or address" },
    { E2BIG, "Argument list too long" },
    { ENOEXEC, "Exec format error" },
    { EBADF, "Bad file descriptor" },
    { ECHILD, "No child processes" },
    { EAGAIN, "Resource temporarily unavailable" },
    { ENOMEM, "Out of memory" },
    { EACCES, "Permission denied" },
    { EFAULT, "Bad address" },
    { ENOTBLK, "Block device required" },
    { EBUSY, "Resource busy" },
    { EEXIST, "File exists" },
    { EXDEV, "Cross-device link" },
    { ENODEV, "No such device" },
    { ENOTDIR, "Not a directory" },
    { EISDIR, "Is a directory" },
    { EINVAL, "Invalid argument" },
    { ENFILE, "Too many open files in system" },
    { EMFILE, "Too many open files" },
    { ENOTTY, "Not a tty" },
    { ETXTBSY, "Text file busy" },
    { EFBIG, "File too large" },
    { ENOSPC, "No space left on device" },
    { ESPIPE, "Invalid seek" },
    { EROFS, "Read-only file system" },
    { EMLINK, "Too many links" },
    { EPIPE, "Broken pipe" },
    { EDOM, "Domain error" },
    { ERANGE, "Result not representable" },
    { EDEADLK, "Resource deadlock would occur" },
    { ENAMETOOLONG, "Filename too long" },
    { ENOLCK, "No locks available" },
    { ENOSYS, "Function not implemented" },
    { ENOTEMPTY, "Directory not empty" },
    { ELOOP, "Symbolic link loop" },
    { ENOMSG, "No message of desired type" },
    { EILSEQ, "Illegal byte sequence" },
    { ENOTSUP, "Not supported" },
    { ETIMEDOUT, "Operation timed out" },
    { EALREADY, "Operation already in progress" },
    { EINPROGRESS, "Operation in progress" },
    { ECANCELED, "Operation canceled" },
    { EOVERFLOW, "Value too large for data type" },
    { EPROTO, "Protocol error" },
    { EBADMSG, "Bad message" },
    { ENODATA, "No data available" },
    { ENOTSOCK, "Not a socket" },
    { ECONNREFUSED, "Connection refused" },
    { ECONNRESET, "Connection reset by peer" },
    { ENOBUFS, "No buffer space available" },
    { ENOTCONN, "Socket not connected" },
    { ETOOMANYREFS, "Too many descriptors in transit" },
    { EHOSTUNREACH, "Host is unreachable" },
    { ENETUNREACH, "Network unreachable" },
    { EADDRINUSE, "Address in use" },
    { EADDRNOTAVAIL, "Address not available" },
    { EDESTADDRREQ, "Destination address required" },
    { EMSGSIZE, "Message too long" },
    { EPROTOTYPE, "Wrong protocol type for socket" },
    { ENOPROTOOPT, "Protocol option not available" },
    { EPROTONOSUPPORT, "Protocol not supported" },
    { ESOCKTNOSUPPORT, "Socket type not supported" },
    { ENETDOWN, "Network is down" },
    { ENETRESET, "Connection aborted by network" },
    { ECONNABORTED, "Connection aborted" },
    { EISCONN, "Socket is connected" },
    { EAFNOSUPPORT, "Address family not supported by protocol" },
    { EDQUOT, "Quota exceeded" },
    { ESTALE, "Stale file handle" },
};

char *strerror(int e)
{
    static char unknown[32];
    size_t i;

    for (i = 0; i < sizeof errors / sizeof errors[0]; i++)
        if (errors[i].num == e)
            return (char *) errors[i].msg;
    snprintf(unknown, sizeof unknown, "Unknown error %d", e);
    return unknown;
}

int strerror_r(int e, char *buf, size_t len)
{
    const char *m = strerror(e);
    size_t n = strlen(m);

    if (n >= len) {
        if (len) {
            memcpy(buf, m, len - 1);
            buf[len - 1] = 0;
        }
        return ERANGE;
    }
    memcpy(buf, m, n + 1);
    return 0;
}

const char *const sys_siglist[] = {
    "Unknown signal 0",
    "Hangup",
    "Interrupt",
    "Quit",
    "Illegal instruction",
    "Trace/breakpoint trap",
    "Aborted",
    "Bus error",
    "Floating point exception",
    "Killed",
    "User defined signal 1",
    "Segmentation fault",
    "User defined signal 2",
    "Broken pipe",
    "Alarm clock",
    "Terminated",
    "Stack fault",
    "Child process status",
    "Continued",
    "Stopped (signal)",
    "Stopped",
    "Stopped (tty input)",
    "Stopped (tty output)",
    "Urgent I/O condition",
    "CPU time limit exceeded",
    "File size limit exceeded",
    "Virtual timer expired",
    "Profiling timer expired",
    "Window changed",
    "I/O possible",
    "Power failure",
    "Bad system call",
};

char *strsignal(int sig)
{
    static char unknown[32];

    if (sig > 0 && sig < NSIG)
        return (char *) sys_siglist[sig];
    snprintf(unknown, sizeof unknown, "Unknown signal %d", sig);
    return unknown;
}
