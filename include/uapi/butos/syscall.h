#ifndef _BUTOS_SYSCALL_H
#define _BUTOS_SYSCALL_H

/*
 * Butos system call numbers.
 *
 * Calling convention (int $0x80): EAX = number, arguments in EBX, ECX, EDX,
 * ESI, EDI, EBP. On return EAX holds the result, or -errno (a value in
 * [-4095, -1]) on failure. Every other register is preserved.
 *
 * Numbers are frozen: append new calls at the end, never renumber.
 */

#define SYS_exit             1
#define SYS_fork             2
#define SYS_read             3
#define SYS_write            4
#define SYS_open             5   /* (path, flags, mode) */
#define SYS_close            6
#define SYS_waitpid          7   /* (pid, int *status, options) */
#define SYS_execve           8   /* (path, argv, envp) */
#define SYS_chdir            9
#define SYS_fchdir          10
#define SYS_getcwd          11   /* (buf, size) -> length incl. NUL */
#define SYS_lseek           12   /* (fd, offset, whence) -> new offset */
#define SYS_getpid          13
#define SYS_getppid         14
#define SYS_kill            15   /* (pid, sig) */
#define SYS_stat            16   /* (path, struct stat *) */
#define SYS_fstat           17   /* (fd, struct stat *) */
#define SYS_lstat           18   /* (path, struct stat *) */
#define SYS_access          19   /* (path, mode) */
#define SYS_unlink          20
#define SYS_mkdir           21   /* (path, mode) */
#define SYS_rmdir           22
#define SYS_rename          23   /* (old, new) */
#define SYS_dup             24
#define SYS_dup2            25
#define SYS_pipe            26   /* (int fds[2]) */
#define SYS_fcntl           27   /* (fd, cmd, arg) */
#define SYS_ioctl           28   /* (fd, request, arg) */
#define SYS_getdents        29   /* (fd, struct dirent *buf, size) -> bytes, 0 at end */
#define SYS_truncate        30   /* (path, length) */
#define SYS_ftruncate       31   /* (fd, length) */
#define SYS_fsync           32
#define SYS_sync            33
#define SYS_umask           34
#define SYS_chmod           35   /* (path, mode) */
#define SYS_fchmod          36
#define SYS_utime           37   /* (path, const struct utimbuf *) NULL = now */
#define SYS_brk             38   /* (addr) -> new break (current one if addr is 0 or invalid) */
#define SYS_mmap            39   /* (addr, len, prot, flags, fd, offset) */
#define SYS_munmap          40   /* (addr, len) */
#define SYS_mprotect        41   /* (addr, len, prot) */
#define SYS_sigaction       42   /* (sig, const struct sigaction *, struct sigaction *) */
#define SYS_sigprocmask     43   /* (how, const sigset_t *, sigset_t *) */
#define SYS_sigreturn       44   /* () called by the signal trampoline */
#define SYS_sigsuspend      45   /* (const sigset_t *) */
#define SYS_sigpending      46   /* (sigset_t *) */
#define SYS_pause           47
#define SYS_alarm           48   /* (seconds) -> seconds left of the previous alarm */
#define SYS_nanosleep       49   /* (const struct timespec *, struct timespec *rem) */
#define SYS_clock_gettime   50   /* (clockid, struct timespec *) */
#define SYS_times           51   /* (struct tms *) -> ticks since boot */
#define SYS_setpgid         52   /* (pid, pgid) */
#define SYS_getpgid         53
#define SYS_setsid          54
#define SYS_getsid          55
#define SYS_uname           56   /* (struct utsname *) */
#define SYS_sethostname     57   /* (name, len) */
#define SYS_reboot          58   /* (cmd, arg) see BUTOS_RB_* */
#define SYS_mount           59   /* (source, target, fstype, flags, data) */
#define SYS_umount          60   /* (target) */
#define SYS_statvfs         61   /* (path, struct statvfs *) */
#define SYS_fstatvfs        62   /* (fd, struct statvfs *) */
#define SYS_poll            63   /* (struct pollfd *, nfds, timeout_ms) */
#define SYS_readv           64   /* (fd, const struct iovec *, count) */
#define SYS_writev          65
#define SYS_getuid          66
#define SYS_getgid          67
#define SYS_geteuid         68
#define SYS_getegid         69
#define SYS_setuid          70
#define SYS_setgid          71
#define SYS_sched_yield     72
#define SYS_klog            73   /* (buf, size, clear) -> bytes of the kernel log copied */
#define SYS_readlink        74   /* (path, buf, size) */
#define SYS_link            75   /* (old, new) */
#define SYS_symlink         76   /* (target, linkpath) */
#define SYS_chown           77   /* (path, uid, gid) */
#define SYS_clock_settime   78   /* (clockid, const struct timespec *) */
#define SYS_getrusage       79   /* (who, struct rusage *) */
#define SYS_wait4           80   /* (pid, int *status, options, struct rusage *) */
#define SYS_pread           81   /* (fd, buf, count, offset) */
#define SYS_pwrite          82
#define SYS_meminfo         83   /* (struct butos_meminfo *) */
#define SYS_socket          84   /* (domain, type | SOCK_*, protocol) */
#define SYS_socketpair      85   /* (domain, type | SOCK_*, protocol, int fds[2]) */
#define SYS_bind            86   /* (fd, const struct sockaddr *, len) */
#define SYS_connect         87   /* (fd, const struct sockaddr *, len) */
#define SYS_listen          88   /* (fd, backlog) */
#define SYS_accept          89   /* (fd, struct sockaddr *, socklen_t *, SOCK_* flags) */
#define SYS_getsockname     90   /* (fd, struct sockaddr *, socklen_t *) */
#define SYS_getpeername     91
#define SYS_sendto          92   /* (fd, buf, len, flags, const struct sockaddr *, addrlen) */
#define SYS_recvfrom        93   /* (fd, buf, len, flags, struct sockaddr *, socklen_t *) */
#define SYS_sendmsg         94   /* (fd, const struct msghdr *, flags) */
#define SYS_recvmsg         95   /* (fd, struct msghdr *, flags) */
#define SYS_shutdown        96   /* (fd, how) */
#define SYS_setsockopt      97   /* (fd, level, name, val, len) */
#define SYS_getsockopt      98   /* (fd, level, name, val, socklen_t *) */
#define SYS_setresuid       99   /* (real, effective, saved), -1 leaves one alone */
#define SYS_getresuid       100  /* (uid_t *, uid_t *, uid_t *) */
#define SYS_setresgid       101
#define SYS_getresgid       102
#define SYS_getgroups       103  /* (count, gid_t *) -> supplementary groups, only counted if count is 0 */
#define SYS_setgroups       104  /* (count, const gid_t *) */
#define SYS_lchown          105  /* (path, uid, gid), doesn't follow links */
#define SYS_fchown          106  /* (fd, uid, gid) */
#define SYS_setitimer       107 /* (which, const struct itimerval *, struct itimerval *old), the alarm is the same timer */
#define SYS_getitimer       108 /* (which, struct itimerval *) */
#define SYS_msync           109 /* (addr, len, flags): always synchronous */
#define SYS_gettid          110
#define SYS_thread_create   111 /* (const struct butos_thread *) -> thread id, see <butos/thread.h> */
#define SYS_thread_exit     112 /* (addr, len): ends the thread and unmaps its stack (len 0: nothing) */
#define SYS_set_tls         113 /* (base) of the segment in %gs */
#define SYS_tkill           114 /* (tid, sig), only threads of the process */
#define SYS_futex           115 /* (int *, op, val, const struct timespec *deadline, clockid) */
#define SYS_sigtimedwait    116 /* (const sigset_t *, siginfo_t *, const struct timespec *) -> signal */
#define SYS_inotify_init1   117 /* (flags) -> fd, see <butos/inotify.h> */
#define SYS_inotify_add_watch 118 /* (fd, path, mask) -> watch */
#define SYS_inotify_rm_watch 119 /* (fd, watch) */
#define SYS_getrandom       120 /* (buf, len, flags) -> len: fit for keys, never waits */

#define SYS_MAX             128

/* SYS_reboot commands */
#define BUTOS_RB_REBOOT     1
#define BUTOS_RB_POWEROFF   2
#define BUTOS_RB_HALT       3
/* Exits QEMU through isa-debug-exit with status (arg & 0x7f) * 2 + 1, for the test suite */
#define BUTOS_RB_TEST_EXIT  4

struct butos_meminfo {
    unsigned long total_kb;     /* usable physical memory */
    unsigned long free_kb;
    unsigned long kheap_kb;     /* kernel heap in use */
    unsigned long procs;        /* live processes */
};

#endif
