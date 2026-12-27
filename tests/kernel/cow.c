/* fork shares pages and copies them on the first write; shared mappings, of memory and of files */
#include "rt.h"

#define MB      (1024 * 1024)
#define RW      (PROT_READ | PROT_WRITE)

static long map(size_t len, int prot, int flags, long fd, long off)
{
    return sc6(mmap, 0, len, prot, flags, fd, off);
}

static char *map_ok(size_t len, int prot, int flags, long fd, long off)
{
    long p = map(len, prot, flags, fd, off);

    if ((unsigned long) p > -4096UL)
        fail("mmap of %lu bytes, flags 0x%x: error %ld", (unsigned long) len, flags, -p);
    return (char *) p;
}

static unsigned long free_kb(void)
{
    struct butos_meminfo mi;

    CHECK_EQ(sc1(meminfo, &mi), 0);
    return mi.free_kb;
}

static int poke(void *p)
{
    *(volatile char *) p = 1;
    return 0;
}

static int peek(void *p)
{
    return *(volatile char *) p;
}

static void copy_on_write(void)
{
    char *p = map_ok(16 * MB, RW, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    unsigned long before, after;
    int go[2], done[2];
    char c;
    pid_t pid;

    for (int i = 0; i < 16 * MB; i += 4096)
        *(int *) (p + i) = i;
    CHECK_EQ(sc1(pipe, go), 0);
    CHECK_EQ(sc1(pipe, done), 0);
    before = free_kb();
    pid = (pid_t) sc0(fork);
    CHECK(pid >= 0);
    if (pid == 0) {
        /* A system call writes on the page too, not only the program */
        sc3(read, go[0], p + 4096, 1);
        for (int i = 8192; i < 16 * MB; i += 4096)
            if (*(int *) (p + i) != i)
                rt_exit(1);
        *(int *) (p + 8192) = -1;
        sc3(write, done[1], "x", 1);
        rt_exit(sc3(read, go[0], &c, 1) == 1 && p[4096] == 'a' && *(int *) p == 0 &&
                *(int *) (p + 8192) == -1 && *(int *) (p + 12288) == 12288 ? 0 : 2);
    }
    after = free_kb();
    if (before - after > 1024)
        fail("fork of 16 MiB took %lu kB", before - after);
    *(int *) p = -2;
    *(int *) (p + 12288) = -2;
    CHECK_EQ(sc3(write, go[1], "a", 1), 1);
    CHECK_EQ(sc3(read, done[0], &c, 1), 1);
    CHECK_EQ(*(int *) (p + 4096), 4096);
    CHECK_EQ(*(int *) (p + 8192), 8192);
    CHECK_EQ(sc3(write, go[1], "b", 1), 1);
    CHECK_EQ(wait_for(pid), 0);
    CHECK_EQ(*(int *) p, -2);

    /* mprotect doesn't let anybody write to a page of both */
    pid = (pid_t) sc0(fork);
    if (pid == 0) {
        if (sc3(mprotect, p, 8192, PROT_READ) || sc3(mprotect, p, 8192, RW))
            rt_exit(1);
        p[0] = 77;
        rt_exit(0);
    }
    CHECK_EQ(wait_for(pid), 0);
    CHECK_EQ(*(int *) p, -2);
    /* Nor does it leave PROT_NONE pages readable */
    CHECK_EQ(sc3(mprotect, p, 4096, PROT_NONE), 0);
    CHECK_EQ(WTERMSIG(wait_for(spawn(peek, p))), SIGSEGV);
    CHECK_EQ(sc3(mprotect, p, 4096, RW), 0);
    CHECK_EQ(*(int *) p, -2);

    for (int i = 0; i < 4; i++)
        sc1(close, i < 2 ? go[i] : done[i - 2]);
    CHECK_EQ(sc2(munmap, p, 16 * MB), 0);
    before = free_kb();
    for (int i = 0; i < 20; i++)
        CHECK_EQ(wait_for(spawn(poke, &pid)), 0);
    after = free_kb();
    if (before > after + 64)
        fail("20 forks lost %lu kB", before - after);
}

static void shared_memory(void)
{
    char *p = map_ok(3 * 4096, RW, MAP_SHARED | MAP_ANONYMOUS, -1, 0);

    CHECK_EQ(p[5000], 0);
    p[0] = 10;
    /* Pages touched before the fork and after it */
    CHECK_EQ(wait_for(spawn(poke, p)), 0);
    CHECK_EQ(p[0], 1);
    CHECK_EQ(wait_for(spawn(poke, p + 2 * 4096)), 0);
    CHECK_EQ(p[2 * 4096], 1);
    /* What is left after a hole is still in its place */
    CHECK_EQ(sc2(munmap, p + 4096, 4096), 0);
    CHECK_EQ(wait_for(spawn(poke, p + 2 * 4096 + 7)), 0);
    CHECK_EQ(p[2 * 4096 + 7], 1);
    CHECK_EQ(sc2(munmap, p, 3 * 4096), 0);
}

static void shared_file(const char *path)
{
    static char buf[10000];
    long fd, ro, n;
    char *a, *b, *priv;
    char c;

    for (int i = 0; i < 10000; i++)
        buf[i] = (char) ('a' + i % 26);
    CHECK_EQ(write_file(path, buf, 10000), 10000);
    fd = sc3(open, path, O_RDWR, 0);
    CHECK(fd >= 0);
    a = map_ok(10000, RW, MAP_SHARED, fd, 0);
    b = map_ok(8192, RW, MAP_SHARED, fd, 4096);
    priv = map_ok(10000, RW, MAP_PRIVATE, fd, 0);
    CHECK(!memcmp(a, buf, 10000));
    CHECK_EQ(a[10001], 0);

    /* Everybody sees a write: other mappings, read, another process */
    a[4100] = 'X';
    CHECK_EQ(b[4], 'X');
    CHECK_EQ(priv[4100], 'X');
    CHECK_EQ(sc4(pread, fd, &c, 1, 4100), 1);
    CHECK_EQ(c, 'X');
    CHECK_EQ(wait_for(spawn(poke, a + 9000)), 0);
    CHECK_EQ(b[9000 - 4096], 1);
    CHECK_EQ(sc4(pread, fd, &c, 1, 9000), 1);
    CHECK_EQ(c, 1);
    /* and mappings see what write does */
    CHECK_EQ(sc4(pwrite, fd, "hello", 5, 4094), 5);
    CHECK(!memcmp(a + 4094, "hello", 5) && !memcmp(b, "llo", 3));

    /* A private one keeps its writes for itself */
    priv[4094] = 'P';
    CHECK_EQ(a[4094], 'h');
    a[4095] = 'Q';
    CHECK_EQ(priv[4095], 'e');
    CHECK_EQ(priv[4094], 'P');

    /* The file is closed, the mapping still writes to it */
    CHECK_EQ(sc1(close, fd), 0);
    a[0] = 'Z';
    CHECK_EQ(sc3(msync, a, 10000, 4), 0);
    CHECK_EQ(read_file(path, buf, sizeof(buf)), 9999);
    CHECK_EQ(buf[0], 'Z');
    a[1] = 'Y';
    CHECK_EQ(sc2(munmap, a, 10000), 0);
    CHECK_EQ(sc2(munmap, b, 8192), 0);
    CHECK_EQ(sc2(munmap, priv, 10000), 0);
    CHECK_EQ(read_file(path, buf, sizeof(buf)), 9999);
    CHECK_EQ(buf[1], 'Y');
    CHECK_EQ(buf[4095], 'Q');

    /* Past the end: SIGBUS, also after a truncation, and zeros where the file grows again */
    fd = sc3(open, path, O_RDWR, 0);
    a = map_ok(5 * 4096, RW, MAP_SHARED, fd, 0);
    CHECK_EQ(a[8192], buf[8192]);
    CHECK_EQ(WTERMSIG(wait_for(spawn(peek, a + 3 * 4096))), SIGBUS);
    CHECK_EQ(sc2(ftruncate, fd, 5000), 0);
    CHECK_EQ(WTERMSIG(wait_for(spawn(peek, a + 8192))), SIGBUS);
    CHECK_EQ(sc4(pread, fd, buf, 1, 5000), 0);
    CHECK_EQ(sc3(read, fd, a + 8192, 10), -EFAULT);
    a[6000] = 9;
    CHECK_EQ(sc2(ftruncate, fd, 12000), 0);
    CHECK_EQ(a[6000], 0);
    CHECK_EQ(a[8192], 0);
    a[12001] = 9;
    CHECK_EQ(sc4(pwrite, fd, "w", 1, 12010), 1);
    CHECK_EQ(a[12001], 0);
    CHECK_EQ(a[12010], 'w');
    CHECK_EQ(sc2(ftruncate, fd, 12000), 0);
    a[11999] = 3;
    CHECK_EQ(sc4(pread, fd, buf, 100, 11990), 10);
    CHECK_EQ(buf[9], 3);

    /* Read-only descriptors */
    ro = sc3(open, path, O_RDONLY, 0);
    CHECK_EQ(map(4096, RW, MAP_SHARED, ro, 0), -EACCES);
    b = map_ok(4096, PROT_READ, MAP_SHARED, ro, 0);
    CHECK_EQ(sc3(mprotect, b, 4096, RW), -EACCES);
    CHECK_EQ(sc2(munmap, b, 4096), 0);
    b = map_ok(4096, RW, MAP_PRIVATE, ro, 0);
    b[0] = 1;
    CHECK_EQ(a[0], 'Z');
    n = map(4096, PROT_READ, MAP_PRIVATE, ro, 0x7ffff000);
    CHECK((unsigned long) n < -4096UL);
    CHECK_EQ(WTERMSIG(wait_for(spawn(peek, (void *) n))), SIGBUS);

    /* The name goes, the memory stays */
    CHECK_EQ(sc1(unlink, path), 0);
    sc1(close, fd);
    sc1(close, ro);
    a[4097] = 5;
    CHECK_EQ(wait_for(spawn(poke, a + 4098)), 0);
    CHECK_EQ(a[4098], 1);
    CHECK_EQ(sc2(munmap, a, 5 * 4096), 0);
    /* The exit of the process drops the rest */
}

int main(int argc, char **argv, char **envp)
{
    unsigned long before;

    (void) argc;
    (void) argv;
    (void) envp;
    copy_on_write();
    before = free_kb();
    shared_memory();
    if (before > free_kb() + 64)
        fail("shared memory lost %lu kB", before - free_kb());
    shared_file("/tmp/cow.dat");
    shared_file("/cow.dat");
    CHECK_EQ(map(4096, PROT_READ, MAP_PRIVATE, sc3(open, "/proc/meminfo", O_RDONLY, 0), 0), -ENODEV);
    return 0;
}
