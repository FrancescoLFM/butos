/* Programs and libraries with damaged headers: whatever they do, the system goes on */
#include <dlfcn.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include "auth.h"
#include "dl.h"

#define N 400

static unsigned seed = 12345;

static unsigned rnd(void)
{
    seed = seed * 1103515245 + 12345;
    return seed >> 16;
}

static char *slurp(const char *path, size_t *len)
{
    struct stat st;
    int fd = open(path, O_RDONLY);
    char *p;

    CHECK(fd >= 0 && fstat(fd, &st) == 0 && (p = malloc((size_t) st.st_size)) != NULL);
    CHECK(read(fd, p, (size_t) st.st_size) == st.st_size && close(fd) == 0);
    *len = (size_t) st.st_size;
    return p;
}

int main(void)
{
    static const unsigned values[] = { 0, 1, 0xFFFFFFFF, 0x7FFFFFFF, 0x80000000, 0xBFFFF000, 0xC0000000, 0xFFFFF000, 0x1000 };
    const char *const files[] = { "/test/dl/bin/pie", "/test/dl/bin/static", "/lib/libc.so.1", "/test/dl/lib/plug.so" };
    int ran = 0, st;

    for (int f = 0; f < 4; f++) {
        size_t len;
        char *good = slurp(files[f], &len), *bad = malloc(len);
        size_t headers = 52 + 32 * (size_t) good[44];

        CHECK(bad != NULL);
        for (int i = 0; i < N / 4; i++) {
            pid_t pid;

            memcpy(bad, good, len);
            for (unsigned n = 1 + rnd() % 3; n > 0; n--) {
                size_t at = 16 + rnd() % (headers - 16);

                if (rnd() & 1) {
                    at &= ~(size_t) 3;
                    memcpy(bad + at, &values[rnd() % (sizeof values / sizeof values[0])], 4);
                } else {
                    bad[at] = (char) rnd();
                }
            }
            unlink("/fstest.elf");
            {
                int fd = open("/fstest.elf", O_WRONLY | O_CREAT | O_TRUNC, 0755);

                /* Sometimes cut */
                CHECK(fd >= 0 && write(fd, bad, rnd() % 8 ? len : rnd() % len) >= 0 && close(fd) == 0);
            }
            pid = fork();
            CHECK(pid >= 0);
            if (pid == 0) {
                int null = open("/dev/null", O_RDWR);

                dup2(null, 0);
                dup2(null, 1);
                dup2(null, 2);
                alarm(2);
                if (setgid(1234) || setuid(1234))
                    _exit(99);
                if (f == 3)
                    _exit(dlopen("/fstest.elf", RTLD_NOW) ? 0 : 1);
                execl("/fstest.elf", "fuzz", (char *) NULL);
                _exit(98);
            }
            CHECK(waitpid(pid, &st, 0) == pid);
            ran += WIFEXITED(st) && WEXITSTATUS(st) == 0;
        }
        free(good);
        free(bad);
    }
    unlink("/fstest.elf");
    printf("%d of %d worked anyway\n", ran, N);
    return 0;
}
