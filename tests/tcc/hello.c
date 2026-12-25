/* tcc compiles, links and runs hello.c; cc and c99 front ends; ELF output */
#include "tt.h"

/* The output must be a static ET_EXEC at 0x08048000 without PT_INTERP */
static int check_elf(const char *path)
{
    unsigned char h[52], ph[32];
    int fd = open(path, O_RDONLY), ok = 1;
    unsigned int phoff, phnum, phentsize;

    if (fd < 0 || read(fd, h, sizeof(h)) != sizeof(h))
        return 0;
    ok = memcmp(h, "\177ELF\1\1", 6) == 0 && h[16] == 2 /* ET_EXEC */ && h[18] == 3 /* i386 */;
    phoff = h[28] | h[29] << 8 | h[30] << 16 | (unsigned) h[31] << 24;
    phentsize = h[42] | h[43] << 8;
    phnum = h[44] | h[45] << 8;
    for (unsigned int i = 0; ok && i < phnum; i++) {
        unsigned int type, vaddr;

        if (lseek(fd, phoff + i * phentsize, SEEK_SET) < 0 || read(fd, ph, 32) != 32)
            ok = 0;
        type = ph[0] | ph[1] << 8 | ph[2] << 16 | (unsigned) ph[3] << 24;
        vaddr = ph[8] | ph[9] << 8 | ph[10] << 16 | (unsigned) ph[11] << 24;
        if (type == 3 /* PT_INTERP */ || type == 2 /* PT_DYNAMIC */)
            ok = 0;
        if (type == 1 && i == 0 && vaddr != 0x08048000)
            ok = 0;
    }
    close(fd);
    return ok;
}

int main(void)
{
    struct prog_result res;

    prog_checks++;
    if (prog_run((char *const[]){ TCC, "-v", NULL }, NULL, &res) < 0) {
        prog_failed++;
        printf("FAIL: can't run tcc -v\n");
    } else {
        if (strstr(res.out, "tcc version") == NULL || strstr(res.out, "butos") == NULL) {
            prog_failed++;
            printf("FAIL: tcc -v: [%s]\n", res.out);
        }
        prog_free(&res);
    }

    BUILD("-o", "/tmp/hello", "data/hello.c");
    RUN("hello, butos\n", 0, "/tmp/hello");
    RUN("hello, butos\narg1=a b\narg2=c\n", 2, "/tmp/hello", "a b", "c");
    prog_checks++;
    if (!check_elf("/tmp/hello")) {
        prog_failed++;
        printf("FAIL: /tmp/hello is not a static ET_EXEC\n");
    }

    /* cc and c99 run tcc */
    RUN("", 0, "/usr/bin/cc", "-o", "/tmp/hello2", "data/hello.c");
    RUN("hello, butos\n", 0, "/tmp/hello2");
    RUN("", 0, "/usr/bin/c99", "-O", "1", "-g", "-s", "-D", "UNUSED=1", "-U", "UNUSED",
        "-o", "/tmp/hello3", "data/hello.c");
    RUN("hello, butos\narg1=x\n", 1, "/tmp/hello3", "x");

    /* default output name */
    if (chdir("/tmp") == 0) {
        BUILD("/test/tcc/data/hello.c");
        RUN("hello, butos\n", 0, "/tmp/a.out");
        unlink("/tmp/a.out");
        chdir("/test/tcc");
    }

    unlink("/tmp/hello");
    unlink("/tmp/hello2");
    unlink("/tmp/hello3");
    return prog_done("hello");
}
