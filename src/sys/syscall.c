#include <sys/syscall.h>
#include <proc/proc.h>
#include <proc/signal.h>
#include <arch/cpu.h>
#include <butos/errno.h>

typedef long (*syscall_fn)(long, long, long, long, long, long);

#define SC(nr, fn)  [nr] = (syscall_fn) (void (*)(void)) (fn)

static const syscall_fn syscall_table[SYS_MAX] = {
    SC(SYS_exit, sys_exit),
    SC(SYS_fork, sys_fork),
    SC(SYS_read, sys_read),
    SC(SYS_write, sys_write),
    SC(SYS_open, sys_open),
    SC(SYS_close, sys_close),
    SC(SYS_waitpid, sys_waitpid),
    SC(SYS_execve, sys_execve),
    SC(SYS_chdir, sys_chdir),
    SC(SYS_fchdir, sys_fchdir),
    SC(SYS_getcwd, sys_getcwd),
    SC(SYS_lseek, sys_lseek),
    SC(SYS_getpid, sys_getpid),
    SC(SYS_getppid, sys_getppid),
    SC(SYS_kill, sys_kill),
    SC(SYS_stat, sys_stat),
    SC(SYS_fstat, sys_fstat),
    SC(SYS_lstat, sys_lstat),
    SC(SYS_access, sys_access),
    SC(SYS_unlink, sys_unlink),
    SC(SYS_mkdir, sys_mkdir),
    SC(SYS_rmdir, sys_rmdir),
    SC(SYS_rename, sys_rename),
    SC(SYS_dup, sys_dup),
    SC(SYS_dup2, sys_dup2),
    SC(SYS_pipe, sys_pipe),
    SC(SYS_fcntl, sys_fcntl),
    SC(SYS_ioctl, sys_ioctl),
    SC(SYS_getdents, sys_getdents),
    SC(SYS_truncate, sys_truncate),
    SC(SYS_ftruncate, sys_ftruncate),
    SC(SYS_fsync, sys_fsync),
    SC(SYS_sync, sys_sync),
    SC(SYS_umask, sys_umask),
    SC(SYS_chmod, sys_chmod),
    SC(SYS_fchmod, sys_fchmod),
    SC(SYS_utime, sys_utime),
    SC(SYS_brk, sys_brk),
    SC(SYS_mmap, sys_mmap),
    SC(SYS_munmap, sys_munmap),
    SC(SYS_mprotect, sys_mprotect),
    SC(SYS_sigaction, sys_sigaction),
    SC(SYS_sigprocmask, sys_sigprocmask),
    SC(SYS_sigreturn, sys_sigreturn),
    SC(SYS_sigsuspend, sys_sigsuspend),
    SC(SYS_sigpending, sys_sigpending),
    SC(SYS_pause, sys_pause),
    SC(SYS_alarm, sys_alarm),
    SC(SYS_nanosleep, sys_nanosleep),
    SC(SYS_clock_gettime, sys_clock_gettime),
    SC(SYS_times, sys_times),
    SC(SYS_setpgid, sys_setpgid),
    SC(SYS_getpgid, sys_getpgid),
    SC(SYS_setsid, sys_setsid),
    SC(SYS_getsid, sys_getsid),
    SC(SYS_uname, sys_uname),
    SC(SYS_sethostname, sys_sethostname),
    SC(SYS_reboot, sys_reboot),
    SC(SYS_mount, sys_mount),
    SC(SYS_umount, sys_umount),
    SC(SYS_statvfs, sys_statvfs),
    SC(SYS_fstatvfs, sys_fstatvfs),
    SC(SYS_poll, sys_poll),
    SC(SYS_readv, sys_readv),
    SC(SYS_writev, sys_writev),
    SC(SYS_getuid, sys_getuid),
    SC(SYS_getgid, sys_getgid),
    SC(SYS_geteuid, sys_geteuid),
    SC(SYS_getegid, sys_getegid),
    SC(SYS_setuid, sys_setuid),
    SC(SYS_setgid, sys_setgid),
    SC(SYS_sched_yield, sys_sched_yield),
    SC(SYS_klog, sys_klog),
    SC(SYS_readlink, sys_readlink),
    SC(SYS_link, sys_link),
    SC(SYS_symlink, sys_symlink),
    SC(SYS_chown, sys_chown),
    SC(SYS_clock_settime, sys_clock_settime),
    SC(SYS_getrusage, sys_getrusage),
    SC(SYS_wait4, sys_wait4),
    SC(SYS_pread, sys_pread),
    SC(SYS_pwrite, sys_pwrite),
    SC(SYS_meminfo, sys_meminfo),
    SC(SYS_socket, sys_socket),
    SC(SYS_socketpair, sys_socketpair),
    SC(SYS_bind, sys_bind),
    SC(SYS_connect, sys_connect),
    SC(SYS_listen, sys_listen),
    SC(SYS_accept, sys_accept),
    SC(SYS_getsockname, sys_getsockname),
    SC(SYS_getpeername, sys_getpeername),
    SC(SYS_sendto, sys_sendto),
    SC(SYS_recvfrom, sys_recvfrom),
    SC(SYS_sendmsg, sys_sendmsg),
    SC(SYS_recvmsg, sys_recvmsg),
    SC(SYS_shutdown, sys_shutdown),
    SC(SYS_setsockopt, sys_setsockopt),
    SC(SYS_getsockopt, sys_getsockopt),
    SC(SYS_setresuid, sys_setresuid),
    SC(SYS_getresuid, sys_getresuid),
    SC(SYS_setresgid, sys_setresgid),
    SC(SYS_getresgid, sys_getresgid),
    SC(SYS_getgroups, sys_getgroups),
    SC(SYS_setgroups, sys_setgroups),
    SC(SYS_lchown, sys_lchown),
    SC(SYS_fchown, sys_fchown),
    SC(SYS_setitimer, sys_setitimer),
    SC(SYS_getitimer, sys_getitimer),
    SC(SYS_msync, sys_msync),
    SC(SYS_gettid, sys_gettid),
    SC(SYS_thread_create, sys_thread_create),
    SC(SYS_thread_exit, sys_thread_exit),
    SC(SYS_set_tls, sys_set_tls),
    SC(SYS_tkill, sys_tkill),
    SC(SYS_futex, sys_futex),
    SC(SYS_sigtimedwait, sys_sigtimedwait),
    SC(SYS_inotify_init1, sys_inotify_init1),
    SC(SYS_getrandom, sys_getrandom),
    SC(SYS_inotify_add_watch, sys_inotify_add_watch),
    SC(SYS_inotify_rm_watch, sys_inotify_rm_watch),
};

void syscall_dispatch(struct trapframe *tf)
{
    uint32_t nr = tf->eax;
    long ret;

    current_thread->syscall_nr = nr;
    current_thread->restart_syscall = 0;
    irq_enable();

    if (nr < SYS_MAX && syscall_table[nr] != NULL)
        ret = syscall_table[nr]((long) tf->ebx, (long) tf->ecx, (long) tf->edx,
                                (long) tf->esi, (long) tf->edi, (long) tf->ebp);
    else
        ret = -ENOSYS;

    fd_drop_held();
    /* sigreturn returns the restored EAX, which must not be taken for an error */
    if (nr != SYS_sigreturn && ret == -ERESTARTSYS) {
        current_thread->restart_syscall = 1;
        ret = -EINTR;
    }
    tf->eax = (uint32_t) ret;
}
