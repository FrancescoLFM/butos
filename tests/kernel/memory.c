/* brk, anonymous and file mmap, munmap, mprotect, stack growth */
#include "rt.h"

#define MB (1024 * 1024)

static long deep(long n)
{
    volatile char pad[1024];

    pad[0] = (char) n;
    pad[1023] = (char) n;
    return n == 0 ? pad[0] : deep(n - 1) + pad[1023] - (char) n + 1;
}

static int use_stack(void *arg)
{
    /* About 2 MiB of stack, well past the initially mapped pages */
    return deep((long) arg) == (long) arg ? 0 : 1;
}

static int write_ro(void *arg)
{
    *(volatile char *) arg = 1;
    return 0;
}

static int touch_unmapped(void *arg)
{
    return *(volatile char *) arg;
}

int main(int argc, char **argv, char **envp)
{
    unsigned long cur, top;
    char *p;
    int status;

    (void) argc;
    (void) argv;
    (void) envp;

    /* brk grows and shrinks; new memory is zero */
    cur = (unsigned long) sc1(brk, 0);
    CHECK(cur >= 0x08048000 && cur < 0x40000000);
    top = (unsigned long) sc1(brk, cur + 4 * MB);
    CHECK_EQ(top, cur + 4 * MB);
    p = (char *) cur;
    for (unsigned long i = 0; i < 4 * MB; i += 4096) {
        CHECK_EQ(p[i], 0);
        p[i] = (char) i;
    }
    CHECK_EQ(p[8192], (char) 8192);
    CHECK_EQ((unsigned long) sc1(brk, cur + 4096), cur + 4096);
    /* Invalid requests leave the break alone */
    CHECK_EQ((unsigned long) sc1(brk, 0xC0000000UL), cur + 4096);

    /* 32 MiB anonymous mapping, every page written */
    p = (char *) sc6(mmap, 0, 32 * MB, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK((unsigned long) p < 0xC0000000UL && ((unsigned long) p & 4095) == 0);
    for (unsigned long i = 0; i < 32 * MB; i += 4096)
        p[i] = (char) (i >> 12);
    for (unsigned long i = 0; i < 32 * MB; i += 4096)
        if (p[i] != (char) (i >> 12))
            fail("mmap page %lu lost its value", i >> 12);
    CHECK_EQ(sc2(munmap, p, 32 * MB), 0);
    status = wait_for(spawn(touch_unmapped, p + 4096));
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);

    /* Repeated map/unmap doesn't leak */
    for (int i = 0; i < 50; i++) {
        p = (char *) sc6(mmap, 0, MB, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK((unsigned long) p < 0xC0000000UL);
        memset(p, i, MB);
        CHECK_EQ(sc2(munmap, p, MB), 0);
    }

    /* Bad arguments */
    CHECK_EQ(sc6(mmap, 0, 0, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0), -EINVAL);
    CHECK_EQ(sc6(mmap, 0, 4096, PROT_READ, MAP_ANONYMOUS, -1, 0), -EINVAL);
    CHECK_EQ(sc6(mmap, 0, 4096, PROT_READ, MAP_PRIVATE, 99, 0), -EBADF);

    /* MAP_FIXED */
    p = (char *) sc6(mmap, 0x20000000, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    CHECK_EQ((unsigned long) p, 0x20000000UL);
    p[8191] = 1;

    /* mprotect read-only: writes fault, reads still work */
    CHECK_EQ(sc3(mprotect, p, 4096, PROT_READ), 0);
    status = wait_for(spawn(write_ro, p));
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
    CHECK_EQ(p[0], 0);
    CHECK_EQ(sc3(mprotect, p, 4096, PROT_READ | PROT_WRITE), 0);
    p[0] = 5;
    CHECK_EQ(sc2(munmap, p, 8192), 0);

    /* Private file mapping: a copy of the file */
    {
        static char data[6000];
        long fd;

        for (int i = 0; i < 6000; i++)
            data[i] = (char) ('a' + i % 26);
        CHECK_EQ(write_file("/tmp/mmap.dat", data, sizeof(data)), 6000);
        fd = sc3(open, "/tmp/mmap.dat", O_RDONLY, 0);
        CHECK(fd >= 0);
        p = (char *) sc6(mmap, 0, 6000, PROT_READ, MAP_PRIVATE, fd, 0);
        CHECK((unsigned long) p < 0xC0000000UL);
        for (int i = 0; i < 6000; i++)
            if (p[i] != data[i])
                fail("file mapping byte %d is %d, expected %d", i, p[i], data[i]);
        CHECK_EQ(p[6001], 0);
        CHECK_EQ(sc2(munmap, p, 6000), 0);
        p = (char *) sc6(mmap, 0, 4096, PROT_READ, MAP_PRIVATE, fd, 4096);
        CHECK(!memcmp(p, data + 4096, 6000 - 4096));
        CHECK_EQ(sc6(mmap, 0, 4096, PROT_READ, MAP_PRIVATE, fd, 100), -EINVAL);
        sc1(close, fd);
        CHECK_EQ(sc1(unlink, "/tmp/mmap.dat"), 0);
    }

    /* The stack grows on demand */
    status = wait_for(spawn(use_stack, (void *) 2000L));
    CHECK_EQ(status, 0);

    /* fork copies memory: the child's writes stay in the child */
    p = (char *) sc6(mmap, 0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    p[0] = 1;
    {
        pid_t pid = sc0(fork);

        if (pid == 0) {
            p[0] = 2;
            rt_exit(p[0] == 2 ? 0 : 1);
        }
        CHECK_EQ(wait_for(pid), 0);
    }
    CHECK_EQ(p[0], 1);
    return 0;
}
