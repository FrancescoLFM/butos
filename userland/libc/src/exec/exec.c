/* exec family with PATH search */

#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <limits.h>
#include "../internal/libc.h"

int execv(const char *path, char *const argv[])
{
    return execve(path, argv, environ);
}

/* Runs a file that is not an executable image as a shell script */
static void exec_script(const char *path, char *const argv[], char *const envp[])
{
    size_t n = 0;
    char **nargv;

    while (argv[n])
        n++;
    nargv = malloc((n + 2) * sizeof *nargv);
    if (!nargv)
        return;
    nargv[0] = "sh";
    nargv[1] = (char *) path;
    if (n > 1)
        memcpy(nargv + 2, argv + 1, (n - 1) * sizeof *nargv);
    nargv[n + 1] = NULL;
    execve("/bin/sh", nargv, envp);
    free(nargv);
}

int __execvpe(const char *file, char *const argv[], char *const envp[])
{
    const char *path, *p, *z;
    char buf[PATH_MAX];
    size_t flen;
    int seen_eacces = 0;

    if (!*file) {
        errno = ENOENT;
        return -1;
    }
    if (strchr(file, '/')) {
        execve(file, argv, envp);
        if (errno == ENOEXEC)
            exec_script(file, argv, envp);
        return -1;
    }
    path = getenv("PATH");
    if (!path)
        path = "/usr/bin:/bin";
    flen = strlen(file);
    for (p = path; ; p = z + 1) {
        size_t dlen;
        z = strchrnul(p, ':');
        dlen = (size_t) (z - p);
        if (dlen + flen + 2 <= sizeof buf) {
            if (dlen) {
                memcpy(buf, p, dlen);
                buf[dlen] = '/';
                memcpy(buf + dlen + 1, file, flen + 1);
            } else {
                memcpy(buf, file, flen + 1);
            }
            execve(buf, argv, envp);
            switch (errno) {
            case EACCES:
                seen_eacces = 1;
                break;
            case ENOEXEC:
                exec_script(buf, argv, envp);
                return -1;
            case ENOENT:
            case ENOTDIR:
                break;
            default:
                return -1;
            }
        }
        if (!*z)
            break;
    }
    errno = seen_eacces ? EACCES : ENOENT;
    return -1;
}

int execvpe(const char *file, char *const argv[], char *const envp[])
{
    return __execvpe(file, argv, envp);
}

int execvp(const char *file, char *const argv[])
{
    return __execvpe(file, argv, environ);
}

/* Collects the variadic arguments of execl* into an array on the stack */
#define COLLECT(arg0, extra)                                    \
    va_list ap;                                                 \
    int argc = 1;                                               \
    va_start(ap, arg0);                                         \
    while (va_arg(ap, char *))                                  \
        argc++;                                                 \
    va_end(ap);                                                 \
    {                                                           \
        char *argv[argc + 1];                                   \
        int i;                                                  \
        va_start(ap, arg0);                                     \
        argv[0] = (char *) arg0;                                \
        for (i = 1; i <= argc; i++)                             \
            argv[i] = va_arg(ap, char *);                       \
        extra                                                   \
        va_end(ap);

int execl(const char *path, const char *arg0, ...)
{
    COLLECT(arg0, )
        return execve(path, argv, environ);
    }
}

int execlp(const char *file, const char *arg0, ...)
{
    COLLECT(arg0, )
        return __execvpe(file, argv, environ);
    }
}

int execle(const char *path, const char *arg0, ...)
{
    COLLECT(arg0, char **envp = va_arg(ap, char **);)
        return execve(path, argv, envp);
    }
}

int fexecve(int fd, char *const argv[], char *const envp[])
{
    char path[32];
    char *p = path + sizeof path;
    unsigned v = (unsigned) fd;

    *--p = 0;
    do
        *--p = (char) ('0' + v % 10);
    while ((v /= 10));
    p -= 14;
    memcpy(p, "/proc/self/fd/", 14);
    execve(p, argv, envp);
    if (errno == ENOENT)
        errno = EBADF;
    return -1;
}
