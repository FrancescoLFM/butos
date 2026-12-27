#ifndef SYS_SYSCALL_H
#define SYS_SYSCALL_H

#include <include/def.h>
#include <arch/idt.h>
#include <butos/time.h>
#include <butos/syscall.h>

/*
 * System call dispatch (int $0x80): EAX number (<butos/syscall.h>),
 * arguments in EBX ECX EDX ESI EDI EBP, result or -errno in EAX.
 * Handlers take their arguments with their natural types: the table casts
 * them to a common six-argument signature (cdecl ignores extra arguments).
 */

void syscall_dispatch(struct trapframe *tf);

/* Process control (sys_proc.c) */
long sys_exit(int status);
long sys_fork(void);
long sys_execve(const char *path, char *const *argv, char *const *envp);
long sys_waitpid(pid_t pid, int *status, int options);
long sys_wait4(pid_t pid, int *status, int options, void *rusage);
long sys_getpid(void);
long sys_getppid(void);
long sys_kill(pid_t pid, int sig);
long sys_setpgid(pid_t pid, pid_t pgid);
long sys_getpgid(pid_t pid);
long sys_setsid(void);
long sys_getsid(pid_t pid);
long sys_getuid(void);
long sys_geteuid(void);
long sys_getgid(void);
long sys_getegid(void);
long sys_setuid(uid_t uid);
long sys_setgid(gid_t gid);
long sys_setresuid(uid_t r, uid_t e, uid_t s);
long sys_getresuid(uid_t *r, uid_t *e, uid_t *s);
long sys_setresgid(gid_t r, gid_t e, gid_t s);
long sys_getresgid(gid_t *r, gid_t *e, gid_t *s);
long sys_getgroups(int count, gid_t *list);
long sys_setgroups(int count, const gid_t *list);
long sys_sched_yield(void);
long sys_gettid(void);
long sys_thread_create(const void *args);
long sys_thread_exit(uintptr_t addr, size_t len);
long sys_set_tls(uintptr_t base);
long sys_futex(int *addr, int op, int val, const void *deadline, int clock);

/* Signals (sys_signal.c) */
long sys_sigaction(int sig, const void *act, void *oldact);
long sys_sigprocmask(int how, const unsigned long *set, unsigned long *oldset);
long sys_sigreturn(void);
long sys_sigsuspend(const unsigned long *mask);
long sys_sigpending(unsigned long *set);
long sys_pause(void);
long sys_getrandom(void *buf, size_t n, unsigned int flags);
long sys_inotify_init1(int flags);
long sys_inotify_add_watch(int fd, const char *path, unsigned int mask);
long sys_inotify_rm_watch(int fd, int wd);
long sys_sigtimedwait(const unsigned long *set, void *info, const void *timeout);
long sys_tkill(pid_t tid, int sig);
long sys_alarm(unsigned int seconds);
long sys_setitimer(int which, const void *unew, void *uold);
long sys_getitimer(int which, void *uvalue);

/* Time (sys_time.c) */
/* Rounded up, never more than an int32_t can hold: 0, or -EINVAL if it isn't a time */
int timespec_to_ticks(const struct timespec *ts, uint32_t *n);
long sys_nanosleep(const void *req, void *rem);
long sys_clock_gettime(int clock, void *ts);
long sys_clock_settime(int clock, const void *ts);
long sys_times(void *buf);
long sys_getrusage(int who, void *usage);

/* Memory (sys_mm.c) */
long sys_brk(uintptr_t addr);
long sys_mmap(uintptr_t addr, size_t len, int prot, int flags, int fd, off_t offset);
long sys_munmap(uintptr_t addr, size_t len);
long sys_mprotect(uintptr_t addr, size_t len, int prot);
long sys_msync(uintptr_t addr, size_t len, int flags);

/* Files (sys_fs.c) */
long sys_open(const char *path, int flags, mode_t mode);
long sys_close(int fd);
long sys_read(int fd, void *buf, size_t count);
long sys_write(int fd, const void *buf, size_t count);
long sys_readv(int fd, const void *iov, int count);
long sys_writev(int fd, const void *iov, int count);
long sys_pread(int fd, void *buf, size_t count, off_t offset);
long sys_pwrite(int fd, const void *buf, size_t count, off_t offset);
long sys_lseek(int fd, off_t offset, int whence);
long sys_dup(int fd);
long sys_dup2(int oldfd, int newfd);
long sys_fcntl(int fd, int cmd, unsigned long arg);
long sys_pipe(int *fds);
long sys_ioctl(int fd, unsigned long request, unsigned long arg);
long sys_getdents(int fd, void *buf, size_t size);
long sys_stat(const char *path, void *st);
long sys_lstat(const char *path, void *st);
long sys_fstat(int fd, void *st);
long sys_access(const char *path, int mode);
long sys_unlink(const char *path);
long sys_mkdir(const char *path, mode_t mode);
long sys_rmdir(const char *path);
long sys_rename(const char *from, const char *to);
long sys_truncate(const char *path, off_t length);
long sys_ftruncate(int fd, off_t length);
long sys_chdir(const char *path);
long sys_fchdir(int fd);
long sys_getcwd(char *buf, size_t size);
long sys_fsync(int fd);
long sys_sync(void);
long sys_umask(mode_t mask);
long sys_chmod(const char *path, mode_t mode);
long sys_fchmod(int fd, mode_t mode);
long sys_utime(const char *path, const void *times);
long sys_chown(const char *path, uid_t uid, gid_t gid);
long sys_lchown(const char *path, uid_t uid, gid_t gid);
long sys_fchown(int fd, uid_t uid, gid_t gid);
long sys_readlink(const char *path, char *buf, size_t size);
long sys_link(const char *from, const char *to);
long sys_symlink(const char *target, const char *path);
long sys_statvfs(const char *path, void *buf);
long sys_fstatvfs(int fd, void *buf);
long sys_mount(const char *source, const char *target, const char *fstype, unsigned long flags,
               const void *data);
long sys_umount(const char *target);

/* Sockets (sys_net.c), addresses are struct sockaddr */
long sys_socket(int domain, int type, int protocol);
long sys_socketpair(int domain, int type, int protocol, int *fds);
long sys_bind(int fd, const void *addr, size_t len);
long sys_connect(int fd, const void *addr, size_t len);
long sys_listen(int fd, int backlog);
long sys_accept(int fd, void *addr, unsigned int *len, int flags);
long sys_getsockname(int fd, void *addr, unsigned int *len);
long sys_getpeername(int fd, void *addr, unsigned int *len);
long sys_sendto(int fd, const void *buf, size_t n, int flags, const void *addr, size_t len);
long sys_recvfrom(int fd, void *buf, size_t n, int flags, void *addr, unsigned int *len);
long sys_sendmsg(int fd, const void *msg, int flags);
long sys_recvmsg(int fd, void *msg, int flags);
long sys_shutdown(int fd, int how);
long sys_setsockopt(int fd, int level, int name, const void *val, size_t len);
long sys_getsockopt(int fd, int level, int name, void *val, unsigned int *len);
/* readv/writev on a socket: one message, iov is already in kernel memory */
struct file;
struct iovec;
long sock_readv(struct file *f, const struct iovec *iov, int count);
long sock_writev(struct file *f, const struct iovec *iov, int count);

/* Miscellaneous (sys_misc.c) */
long sys_uname(void *buf);
long sys_sethostname(const char *name, size_t len);
long sys_reboot(int cmd, int arg);
long sys_klog(char *buf, size_t size, int clear);
long sys_meminfo(void *info);
long sys_poll(void *fds, unsigned int nfds, int timeout);

#endif
