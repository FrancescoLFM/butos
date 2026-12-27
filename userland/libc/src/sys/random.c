#include <sys/random.h>
#include "../internal/syscall.h"

ssize_t getrandom(void *buf, size_t n, unsigned flags)
{
    return __sc3(SYS_getrandom, buf, n, flags);
}

int getentropy(void *buf, size_t n)
{
    if (n > 256) {
        errno = EIO;
        return -1;
    }
    return getrandom(buf, n, 0) < 0 ? -1 : 0;
}
