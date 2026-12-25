/* Bad user pointers make system calls fail with EFAULT instead of crashing anything */
#include "rt.h"

#define KERNEL ((void *) 0xC0100000)
#define LOW    ((void *) 16)
#define HIGH   ((void *) 0xBFFFFFF0)

int main(int argc, char **argv, char **envp)
{
    int fds[2];
    long fd;
    char *edge;

    (void) argc;
    (void) argv;
    (void) envp;

    fd = sc3(open, "/dev/zero", O_RDONLY, 0);
    CHECK(fd >= 0);
    CHECK_EQ(sc3(read, fd, NULL, 10), -EFAULT);
    CHECK_EQ(sc3(read, fd, KERNEL, 10), -EFAULT);
    CHECK_EQ(sc3(read, fd, LOW, 10), -EFAULT);
    CHECK_EQ(sc3(read, fd, (void *) 0xBFFFFFFF, 0x100), -EFAULT);
    sc1(close, fd);

    fd = sc3(open, "/dev/null", O_WRONLY, 0);
    CHECK_EQ(sc3(write, fd, KERNEL, 10), -EFAULT);
    CHECK_EQ(sc3(write, fd, LOW, 10), -EFAULT);
    sc1(close, fd);

    CHECK_EQ(sc3(open, NULL, O_RDONLY, 0), -EFAULT);
    CHECK_EQ(sc3(open, KERNEL, O_RDONLY, 0), -EFAULT);
    CHECK_EQ(sc2(stat, "/", KERNEL), -EFAULT);
    CHECK_EQ(sc2(stat, LOW, NULL), -EFAULT);
    CHECK_EQ(sc1(pipe, KERNEL), -EFAULT);
    CHECK_EQ(sc1(pipe, NULL), -EFAULT);
    CHECK_EQ(sc2(getcwd, KERNEL, 100), -EFAULT);
    CHECK_EQ(sc1(uname, KERNEL), -EFAULT);
    CHECK_EQ(sc2(clock_gettime, CLOCK_REALTIME, KERNEL), -EFAULT);
    CHECK_EQ(sc2(nanosleep, KERNEL, NULL), -EFAULT);
    CHECK_EQ(sc3(sigaction, SIGUSR1, KERNEL, NULL), -EFAULT);
    CHECK_EQ(sc3(sigprocmask, SIG_BLOCK, LOW, NULL), -EFAULT);
    CHECK_EQ(sc3(waitpid, -1, KERNEL, WNOHANG), -ECHILD);
    CHECK_EQ(sc1(chdir, LOW), -EFAULT);
    CHECK_EQ(sc1(mkdir, KERNEL), -EFAULT);

    /* A path running off the end of a mapping */
    edge = (char *) sc6(mmap, 0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    memset(edge, 'a', 4096);
    CHECK_EQ(sc3(open, edge, O_RDONLY, 0), -ENAMETOOLONG);
    CHECK_EQ(sc2(munmap, edge, 4096), 0);
    CHECK_EQ(sc3(open, edge, O_RDONLY, 0), -EFAULT);

    /* The process is still fine */
    CHECK_EQ(sc1(pipe, fds), 0);
    CHECK_EQ(sc3(write, fds[1], HIGH, 0), 0);
    sc1(close, fds[0]);
    sc1(close, fds[1]);

    /* Unknown system calls */
    CHECK_EQ(__syscall0(127), -ENOSYS);
    CHECK_EQ(__syscall0(5000), -ENOSYS);
    CHECK_EQ(__syscall0(-1), -ENOSYS);
    return 0;
}
