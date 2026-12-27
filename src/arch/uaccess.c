#include <arch/uaccess.h>
#include <mm/vmm.h>
#include <butos/errno.h>

extern int __copy_user(void *dst, const void *src, size_t n);
extern long __strncpy_user(char *dst, const char *src, size_t max);
extern char uaccess_start[], uaccess_end[], uaccess_fault[];

int user_range_ok(const void *p, size_t n)
{
    uintptr_t start = (uintptr_t) p;

    return start < USER_END && n <= USER_END - start;
}

int copy_from_user(void *dst, const void *usrc, size_t n)
{
    if (!user_range_ok(usrc, n))
        return -EFAULT;
    if (n == 0)
        return 0;

    return __copy_user(dst, usrc, n);
}

int copy_to_user(void *udst, const void *src, size_t n)
{
    if (!user_range_ok(udst, n))
        return -EFAULT;
    if (n == 0)
        return 0;

    return __copy_user(udst, src, n);
}

long strncpy_from_user(char *dst, const char *usrc, size_t size)
{
    uintptr_t start = (uintptr_t) usrc;
    size_t max = size;
    long len;

    if (start >= USER_END || size == 0)
        return -EFAULT;
    if (max > USER_END - start)
        max = USER_END - start;

    len = __strncpy_user(dst, usrc, max);
    if (len < 0)
        return len;
    if ((size_t) len == max) {
        dst[size - 1] = '\0';
        return max < size ? -EFAULT : -ENAMETOOLONG;
    }

    return len;
}

int uaccess_fixup(struct trapframe *tf)
{
    if (tf->eip < (uint32_t) uaccess_start || tf->eip >= (uint32_t) uaccess_end)
        return 0;
    tf->eip = (uint32_t) uaccess_fault;

    return 1;
}
