#include <sys/syscall.h>
#include <proc/proc.h>
#include <arch/uaccess.h>
#include <mm/vmm.h>
#include <mm/kheap.h>
#include <mm/pmm.h>
#include <butos/errno.h>
#include <butos/mman.h>

long sys_brk(uintptr_t addr)
{
    return (long) mm_brk(current->mm, addr);
}

/* MAP_PRIVATE file mappings are copies of the file taken at mmap time */
static long mmap_file(uintptr_t addr, size_t len, int prot, int flags, int fd, off_t offset)
{
    struct file *f = fd_get(fd);
    uint8_t *buf;
    long base;
    size_t done = 0;

    if (f == NULL)
        return -EBADF;
    if (!S_ISREG(f->mode) || f->ops->read == NULL)
        return -ENODEV;
    if ((offset & (PAGE_SIZE - 1)) || offset < 0)
        return -EINVAL;
    if ((f->flags & O_ACCMODE) == O_WRONLY)
        return -EACCES;
    base = mm_mmap(current->mm, addr, len, (uint32_t) prot | PROT_WRITE, (uint32_t) flags);
    /* Addresses above 2 GiB are negative as long: only -4095..-1 are errors */
    if (IS_ERR_VALUE(base))
        return base;
    buf = kalloc(PAGE_SIZE);
    if (buf == NULL) {
        mm_munmap(current->mm, (uintptr_t) base, len);
        return -ENOMEM;
    }
    while (done < len) {
        off_t pos = offset + (off_t) done;
        ssize_t r = f->ops->read(f, buf, MIN(PAGE_SIZE, len - done), &pos);

        if (r <= 0)
            break;
        if (copy_to_user((void *) (base + done), buf, (size_t) r))
            break;
        done += (size_t) r;
    }
    kfree(buf);
    mm_mprotect(current->mm, (uintptr_t) base, len, (uint32_t) prot);

    return base;
}

long sys_mmap(uintptr_t addr, size_t len, int prot, int flags, int fd, off_t offset)
{
    if (!(flags & (MAP_PRIVATE | MAP_SHARED)) || (prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC)))
        return -EINVAL;
    if (len == 0)
        return -EINVAL;
    if (!(flags & MAP_ANONYMOUS))
        return mmap_file(addr, len, prot, flags, fd, offset);

    return mm_mmap(current->mm, addr, len, (uint32_t) prot, (uint32_t) flags);
}

long sys_munmap(uintptr_t addr, size_t len)
{
    return mm_munmap(current->mm, addr, len);
}

long sys_mprotect(uintptr_t addr, size_t len, int prot)
{
    if (prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC))
        return -EINVAL;

    return mm_mprotect(current->mm, addr, len, (uint32_t) prot);
}
