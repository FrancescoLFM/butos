#ifndef TESTS_RT_RT_H
#define TESTS_RT_RT_H

/*
 * Tiny runtime of the kernel tests: raw system calls (no libc), formatted
 * output and check macros. A failed check prints "<test>: <reason>" on
 * stderr and exits with status 1; the runner (/test/run) prints PASS/FAIL.
 */

#include <butos/syscall_raw.h>
#include <butos/errno.h>
#include <butos/fcntl.h>
#include <butos/signal.h>
#include <butos/stat.h>
#include <butos/wait.h>
#include <butos/time.h>
#include <butos/mman.h>
#include <butos/dirent.h>
#include <butos/ioctl.h>
#include <butos/termios.h>
#include <butos/poll.h>
#include <butos/utsname.h>
#include <stdarg.h>

typedef unsigned long size_t;
typedef long ssize_t;
typedef int pid_t;

#define NULL ((void *) 0)

#define L(x)                    ((long) (x))
#define sc0(n)                  __syscall0(SYS_##n)
#define sc1(n, a)               __syscall1(SYS_##n, L(a))
#define sc2(n, a, b)            __syscall2(SYS_##n, L(a), L(b))
#define sc3(n, a, b, c)         __syscall3(SYS_##n, L(a), L(b), L(c))
#define sc4(n, a, b, c, d)      __syscall4(SYS_##n, L(a), L(b), L(c), L(d))
#define sc5(n, a, b, c, d, e)   __syscall5(SYS_##n, L(a), L(b), L(c), L(d), L(e))
#define sc6(n, a, b, c, d, e, f) __syscall6(SYS_##n, L(a), L(b), L(c), L(d), L(e), L(f))

#define WIFEXITED(s)    (((s) & 0x7f) == 0)
#define WEXITSTATUS(s)  (((s) >> 8) & 0xff)
#define WIFSIGNALED(s)  (((s) & 0x7f) != 0 && ((s) & 0x7f) != 0x7f)
#define WTERMSIG(s)     ((s) & 0x7f)
#define WCOREDUMP(s)    ((s) & 0x80)
#define WIFSTOPPED(s)   (((s) & 0xff) == 0x7f)
#define WSTOPSIG(s)     WEXITSTATUS(s)
#define WIFCONTINUED(s) ((s) == 0xffff)

extern const char *test_name;
extern char **environ;

int main(int argc, char **argv, char **envp);

void *memset(void *s, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
char *strcpy(char *d, const char *s);
char *strstr(const char *h, const char *n);

int rt_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int rt_snprintf(char *buf, size_t size, const char *fmt, ...);
void rt_fprintf(int fd, const char *fmt, ...);
#define rt_printf(...)  rt_fprintf(1, __VA_ARGS__)

__attribute__((noreturn)) void fail(const char *fmt, ...);
__attribute__((noreturn)) void rt_exit(int code);

#define CHECK(c) \
    do { if (!(c)) fail("%s:%d: check failed: %s", __FILE__, __LINE__, #c); } while (0)
#define CHECK_EQ(a, b) \
    do { long _a = (long) (a), _b = (long) (b); \
         if (_a != _b) fail("%s:%d: %s is %ld, expected %ld", __FILE__, __LINE__, #a, _a, _b); } while (0)

/* Installs a handler with the runtime restorer, returns the raw syscall result */
long sig_handle(int sig, void (*handler)(int), unsigned long flags);
long sig_default(int sig);
/* Monotonic milliseconds */
long now_ms(void);
void sleep_ms(long ms);
/* fork() that fails the test on error; the child runs fn and exits with its result */
pid_t spawn(int (*fn)(void *), void *arg);
/* waitpid(pid) that fails the test on error, returns the status */
int wait_for(pid_t pid);
/* Reads exactly n bytes unless EOF/error, returns the bytes read */
long read_full(int fd, void *buf, size_t n);
long write_full(int fd, const void *buf, size_t n);
/* Whole file into buf (NUL-terminated), returns its length or -errno */
long read_file(const char *path, char *buf, size_t size);
long write_file(const char *path, const char *data, size_t n);

#endif
