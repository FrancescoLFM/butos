/* shm_open, shared mappings and msync; sigwait and signals sent to a thread */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "t.h"

#define OK(cond) CHECK(cond, "%s", #cond)

static void shared_memory(void)
{
    int fd, other;
    char *a, *b;
    pid_t pid;

    shm_unlink("/butos-test");
    OK(shm_open("/butos-test", O_RDWR, 0) == -1 && errno == ENOENT);
    OK(shm_open("/a/b", O_RDWR | O_CREAT, 0600) == -1 && errno == EINVAL);
    fd = shm_open("/butos-test", O_RDWR | O_CREAT | O_EXCL, 0600);
    OK(fd >= 0 && ftruncate(fd, 8192) == 0);
    other = shm_open("/butos-test", O_RDONLY, 0);
    a = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    b = mmap(NULL, 8192, PROT_READ, MAP_SHARED, other, 0);
    OK(a != MAP_FAILED && b != MAP_FAILED);
    close(fd);
    close(other);
    OK(shm_unlink("/butos-test") == 0 && shm_unlink("/butos-test") == -1);
    pid = fork();
    if (pid == 0) {
        strcpy(a + 5000, "from the child");
        _exit(0);
    }
    waitpid(pid, NULL, 0);
    OK(!strcmp(b + 5000, "from the child"));
    munmap(a, 8192);
    munmap(b, 8192);
}

static void file_mapping(void)
{
    static const char path[] = "/var/shm.test";
    char buf[16] = "";
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    char *p;

    OK(fd >= 0 && ftruncate(fd, 100) == 0);
    p = mmap(NULL, 100, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    OK(p != MAP_FAILED);
    memcpy(p + 10, "mapped", 6);
    OK(msync(p, 100, MS_SYNC) == 0);
    OK(pread(fd, buf, 6, 10) == 6 && !strcmp(buf, "mapped"));
    OK(msync(p + 1, 100, MS_SYNC) == -1 && errno == EINVAL);
    munmap(p, 100);
    OK(msync(p, 100, MS_SYNC) == -1 && errno == ENOMEM);
    close(fd);
    unlink(path);
}

static pthread_t handled_by;
static volatile int handled;

static void on_usr2(int sig)
{
    (void) sig;
    handled_by = pthread_self();
    handled = 1;
}

static void *waiter(void *arg)
{
    sigset_t set;
    int sig = 0;

    (void) arg;
    sigemptyset(&set);
    sigaddset(&set, SIGUSR1);
    OK(sigwait(&set, &sig) == 0);
    while (!handled)
        usleep(1000);
    return (void *) (long) sig;
}

static void signals(void)
{
    struct timespec soon = { 0, 20000000 };
    struct sigaction sa;
    siginfo_t si;
    sigset_t set;
    pthread_t t;
    void *r;

    sigemptyset(&set);
    sigaddset(&set, SIGUSR1);
    OK(pthread_sigmask(SIG_BLOCK, &set, NULL) == 0);
    OK(sigtimedwait(&set, &si, &soon) == -1 && errno == EAGAIN);
    raise(SIGUSR1);
    OK(sigwaitinfo(&set, &si) == SIGUSR1 && si.si_signo == SIGUSR1 && si.si_pid == getpid());

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_usr2;
    sigaction(SIGUSR2, &sa, NULL);
    OK(pthread_create(&t, NULL, waiter, NULL) == 0);
    usleep(20000);
    kill(getpid(), SIGUSR1);
    OK(pthread_kill(t, SIGUSR2) == 0);
    OK(pthread_join(t, &r) == 0 && (long) r == SIGUSR1);
    OK(pthread_equal(handled_by, t));
    OK(pthread_kill(pthread_self(), 99) == EINVAL);
}

int main(void)
{
    shared_memory();
    file_mapping();
    signals();
    return t_done("shm");
}
