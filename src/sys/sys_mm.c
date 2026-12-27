#include <sys/syscall.h>
#include <proc/proc.h>
#include <arch/uaccess.h>
#include <mm/vmm.h>
#include <fs/vfs.h>
#include <mm/pmm.h>
#include <butos/errno.h>
#include <butos/mman.h>

long sys_brk(uintptr_t addr)
{
    return (long) mm_brk(current->mm, addr);
}

static long mmap_device(struct file *f, uintptr_t addr, size_t len, int prot, int flags, off_t offset)
{
    uint32_t maxprot = PROT_READ | PROT_EXEC;
    uintptr_t phys;
    int err;

    if (!(flags & MAP_SHARED) || (offset & (PAGE_SIZE - 1)) || offset < 0 || len > USER_END)
        return -EINVAL;
    if ((f->flags & O_ACCMODE) == O_RDWR)
        maxprot |= PROT_WRITE;
    if ((f->flags & O_ACCMODE) == O_WRONLY || ((uint32_t) prot & ~maxprot))
        return -EACCES;
    err = f->ops->mmap(f, offset, ALIGN_UP(len, PAGE_SIZE), &phys);
    if (err)
        return err;

    return mm_mmap_device(current->mm, addr, len, (uint32_t) prot, (uint32_t) flags, phys, maxprot);
}

static long mmap_file(uintptr_t addr, size_t len, int prot, int flags, int fd, off_t offset)
{
    uint32_t maxprot = PROT_READ | PROT_WRITE | PROT_EXEC;
    struct file *f = fd_get(fd);

    if (f == NULL)
        return -EBADF;
    if (f->ops->mmap != NULL)
        return mmap_device(f, addr, len, prot, flags, offset);
    if (!S_ISREG(f->mode) || f->vnode == NULL || !(f->vnode->ops->getpage != NULL || f->vnode->ops->cache_pages))
        return -ENODEV;
    if ((offset & (PAGE_SIZE - 1)) || offset < 0)
        return -EINVAL;
    if ((f->flags & O_ACCMODE) == O_WRONLY)
        return -EACCES;
    if ((flags & MAP_SHARED) && (f->flags & O_ACCMODE) != O_RDWR)
        maxprot &= ~(uint32_t) PROT_WRITE;
    if ((uint32_t) prot & ~maxprot)
        return -EACCES;

    return mm_mmap_object(current->mm, addr, len, (uint32_t) prot, (uint32_t) flags, f->vnode,
                          (uint32_t) offset / PAGE_SIZE, maxprot);
}

long sys_mmap(uintptr_t addr, size_t len, int prot, int flags, int fd, off_t offset)
{
    if (!(flags & (MAP_PRIVATE | MAP_SHARED)) || (prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC)))
        return -EINVAL;
    if (len == 0)
        return -EINVAL;
    if (!(flags & MAP_ANONYMOUS))
        return mmap_file(addr, len, prot, flags, fd, offset);
    if (flags & MAP_SHARED)
        return mm_mmap_object(current->mm, addr, len, (uint32_t) prot, (uint32_t) flags, NULL, 0,
                              PROT_READ | PROT_WRITE | PROT_EXEC);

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

long sys_msync(uintptr_t addr, size_t len, int flags)
{
    (void) flags;

    return mm_msync(current->mm, addr, len);
}
