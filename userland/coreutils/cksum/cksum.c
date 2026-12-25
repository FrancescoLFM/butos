/* cksum [file...]: POSIX CRC-32 (polynomial 0x04C11DB7, length appended,
   complemented) and byte count of each file */

#include <err.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
#include "cu.h"

static uint32_t table[256];

static void make_table(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i << 24;
        for (int k = 0; k < 8; k++)
            c = c & 0x80000000u ? (c << 1) ^ 0x04c11db7u : c << 1;
        table[i] = c;
    }
}

static int crc_fd(int fd, uint32_t *crc, unsigned long long *len)
{
    static unsigned char buf[32768];
    uint32_t c = 0;
    unsigned long long n = 0;
    ssize_t r;

    while ((r = read(fd, buf, sizeof buf)) > 0) {
        for (ssize_t i = 0; i < r; i++)
            c = (c << 8) ^ table[(c >> 24) ^ buf[i]];
        n += (unsigned long long) r;
    }
    if (r < 0)
        return -1;
    for (unsigned long long l = n; l; l >>= 8)
        c = (c << 8) ^ table[(c >> 24) ^ (l & 0xff)];
    *crc = ~c;
    *len = n;
    return 0;
}

int main(int argc, char *argv[])
{
    int status = 0, i = 1;

    make_table();
    if (argc > 1 && argv[1][0] == '-' && argv[1][1] == '-' && argv[1][2] == '\0')
        i++;
    else if (argc > 1 && argv[1][0] == '-' && argv[1][1] != '\0')
        cu_usage(1, "cksum [file...]");
    if (i >= argc) {
        uint32_t crc;
        unsigned long long len;
        if (crc_fd(STDIN_FILENO, &crc, &len) < 0)
            err(1, "stdin");
        printf("%u %llu\n", (unsigned) crc, len);
        return cu_finish(0);
    }
    for (; i < argc; i++) {
        uint32_t crc;
        unsigned long long len;
        int fd = cu_open_in(argv[i]);
        if (fd < 0 || crc_fd(fd, &crc, &len) < 0) {
            warn("%s", argv[i]);
            status = 1;
        } else {
            printf("%u %llu %s\n", (unsigned) crc, len, argv[i]);
        }
        if (fd >= 0)
            cu_close_in(fd);
    }
    return cu_finish(status);
}
