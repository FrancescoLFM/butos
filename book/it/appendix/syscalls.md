# Tabella delle system call

L'elenco completo, generato da `include/uapi/butos/syscall.h`. Il numero va in EAX, gli argomenti in EBX, ECX, EDX, ESI, EDI, EBP; il risultato torna in EAX. [System call](../processes/system-calls) spiega come funziona.

Le note sono i commenti dell'header, in inglese. Quando non ce n'è una, la chiamata è quella di POSIX con lo stesso nome.

<!-- table -->
| | | |
|--:|---|---|
| 1 | `exit` |  |
| 2 | `fork` |  |
| 3 | `read` |  |
| 4 | `write` |  |
| 5 | `open` | `(path, flags, mode)` |
| 6 | `close` |  |
| 7 | `waitpid` | `(pid, int *status, options)` |
| 8 | `execve` | `(path, argv, envp)` |
| 9 | `chdir` |  |
| 10 | `fchdir` |  |
| 11 | `getcwd` | `(buf, size) -> length incl. NUL` |
| 12 | `lseek` | `(fd, offset, whence) -> new offset` |
| 13 | `getpid` |  |
| 14 | `getppid` |  |
| 15 | `kill` | `(pid, sig)` |
| 16 | `stat` | `(path, struct stat *)` |
| 17 | `fstat` | `(fd, struct stat *)` |
| 18 | `lstat` | `(path, struct stat *)` |
| 19 | `access` | `(path, mode)` |
| 20 | `unlink` |  |
| 21 | `mkdir` | `(path, mode)` |
| 22 | `rmdir` |  |
| 23 | `rename` | `(old, new)` |
| 24 | `dup` |  |
| 25 | `dup2` |  |
| 26 | `pipe` | `(int fds[2])` |
| 27 | `fcntl` | `(fd, cmd, arg)` |
| 28 | `ioctl` | `(fd, request, arg)` |
| 29 | `getdents` | `(fd, struct dirent *buf, size) -> bytes, 0 at end` |
| 30 | `truncate` | `(path, length)` |
| 31 | `ftruncate` | `(fd, length)` |
| 32 | `fsync` |  |
| 33 | `sync` |  |
| 34 | `umask` |  |
| 35 | `chmod` | `(path, mode)` |
| 36 | `fchmod` |  |
| 37 | `utime` | `(path, const struct utimbuf *) NULL = now` |
| 38 | `brk` | `(addr) -> new break (current one if addr is 0 or invalid)` |
| 39 | `mmap` | `(addr, len, prot, flags, fd, offset)` |
| 40 | `munmap` | `(addr, len)` |
| 41 | `mprotect` | `(addr, len, prot)` |
| 42 | `sigaction` | `(sig, const struct sigaction *, struct sigaction *)` |
| 43 | `sigprocmask` | `(how, const sigset_t *, sigset_t *)` |
| 44 | `sigreturn` | `() called by the signal trampoline` |
| 45 | `sigsuspend` | `(const sigset_t *)` |
| 46 | `sigpending` | `(sigset_t *)` |
| 47 | `pause` |  |
| 48 | `alarm` | `(seconds) -> seconds left of the previous alarm` |
| 49 | `nanosleep` | `(const struct timespec *, struct timespec *rem)` |
| 50 | `clock_gettime` | `(clockid, struct timespec *)` |
| 51 | `times` | `(struct tms *) -> ticks since boot` |
| 52 | `setpgid` | `(pid, pgid)` |
| 53 | `getpgid` |  |
| 54 | `setsid` |  |
| 55 | `getsid` |  |
| 56 | `uname` | `(struct utsname *)` |
| 57 | `sethostname` | `(name, len)` |
| 58 | `reboot` | `(cmd, arg) see BUTOS_RB_*` |
| 59 | `mount` | `(source, target, fstype, flags, data)` |
| 60 | `umount` | `(target)` |
| 61 | `statvfs` | `(path, struct statvfs *)` |
| 62 | `fstatvfs` | `(fd, struct statvfs *)` |
| 63 | `poll` | `(struct pollfd *, nfds, timeout_ms)` |
| 64 | `readv` | `(fd, const struct iovec *, count)` |
| 65 | `writev` |  |
| 66 | `getuid` |  |
| 67 | `getgid` |  |
| 68 | `geteuid` |  |
| 69 | `getegid` |  |
| 70 | `setuid` |  |
| 71 | `setgid` |  |
| 72 | `sched_yield` |  |
| 73 | `klog` | `(buf, size, clear) -> bytes of the kernel log copied` |
| 74 | `readlink` | `(path, buf, size)` |
| 75 | `link` | `(old, new)` |
| 76 | `symlink` | `(target, linkpath)` |
| 77 | `chown` | `(path, uid, gid)` |
| 78 | `clock_settime` | `(clockid, const struct timespec *)` |
| 79 | `getrusage` | `(who, struct rusage *)` |
| 80 | `wait4` | `(pid, int *status, options, struct rusage *)` |
| 81 | `pread` | `(fd, buf, count, offset)` |
| 82 | `pwrite` |  |
| 83 | `meminfo` | `(struct butos_meminfo *)` |
| 84 | `socket` | `(domain, type \| SOCK_*, protocol)` |
| 85 | `socketpair` | `(domain, type \| SOCK_*, protocol, int fds[2])` |
| 86 | `bind` | `(fd, const struct sockaddr *, len)` |
| 87 | `connect` | `(fd, const struct sockaddr *, len)` |
| 88 | `listen` | `(fd, backlog)` |
| 89 | `accept` | `(fd, struct sockaddr *, socklen_t *, SOCK_* flags)` |
| 90 | `getsockname` | `(fd, struct sockaddr *, socklen_t *)` |
| 91 | `getpeername` |  |
| 92 | `sendto` | `(fd, buf, len, flags, const struct sockaddr *, addrlen)` |
| 93 | `recvfrom` | `(fd, buf, len, flags, struct sockaddr *, socklen_t *)` |
| 94 | `sendmsg` | `(fd, const struct msghdr *, flags)` |
| 95 | `recvmsg` | `(fd, struct msghdr *, flags)` |
| 96 | `shutdown` | `(fd, how)` |
| 97 | `setsockopt` | `(fd, level, name, val, len)` |
| 98 | `getsockopt` | `(fd, level, name, val, socklen_t *)` |
| 99 | `setresuid` | `(real, effective, saved), -1 leaves one alone` |
| 100 | `getresuid` | `(uid_t *, uid_t *, uid_t *)` |
| 101 | `setresgid` |  |
| 102 | `getresgid` |  |
| 103 | `getgroups` | `(count, gid_t *) -> supplementary groups, only counted if count is 0` |
| 104 | `setgroups` | `(count, const gid_t *)` |
| 105 | `lchown` | `(path, uid, gid), doesn't follow links` |
| 106 | `fchown` | `(fd, uid, gid)` |
| 107 | `setitimer` | `(which, const struct itimerval *, struct itimerval *old), the alarm is the same timer` |
| 108 | `getitimer` | `(which, struct itimerval *)` |
| 109 | `msync` | `(addr, len, flags): always synchronous` |
| 110 | `gettid` |  |
| 111 | `thread_create` | `(const struct butos_thread *) -> thread id, see <butos/thread.h>` |
| 112 | `thread_exit` | `(addr, len): ends the thread and unmaps its stack (len 0: nothing)` |
| 113 | `set_tls` | `(base) of the segment in %gs` |
| 114 | `tkill` | `(tid, sig), only threads of the process` |
| 115 | `futex` | `(int *, op, val, const struct timespec *deadline, clockid)` |
| 116 | `sigtimedwait` | `(const sigset_t *, siginfo_t *, const struct timespec *) -> signal` |
| 117 | `inotify_init1` | `(flags) -> fd, see <butos/inotify.h>` |
| 118 | `inotify_add_watch` | `(fd, path, mask) -> watch` |
| 119 | `inotify_rm_watch` | `(fd, watch)` |
| 120 | `getrandom` | `(buf, len, flags) -> len: fit for keys, never waits` |
<!-- end of the table -->
