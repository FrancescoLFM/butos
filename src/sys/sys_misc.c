#include <sys/syscall.h>
#include <proc/proc.h>
#include <proc/sched.h>
#include <fs/vfs.h>
#include <arch/cpu.h>
#include <arch/pit.h>
#include <arch/uaccess.h>
#include <include/asm.h>
#include <include/version.h>
#include <libs/klog.h>
#include <libs/print.h>
#include <libs/random.h>
#include <libs/string.h>
#include <mm/kheap.h>
#include <mm/pmm.h>
#include <butos/errno.h>
#include <butos/poll.h>
#include <butos/utsname.h>

#define POLL_MAX    256

static char hostname[BUTOS_UTS_LEN] = BUTOS_NODENAME;

long sys_uname(void *ubuf)
{
    struct utsname u;

    memset(&u, 0, sizeof(u));
    strcpy(u.sysname, BUTOS_SYSNAME);
    strcpy(u.nodename, hostname);
    strcpy(u.release, BUTOS_RELEASE);
    strcpy(u.version, BUTOS_VERSION);
    strcpy(u.machine, BUTOS_MACHINE);

    return copy_to_user(ubuf, &u, sizeof(u));
}

long sys_sethostname(const char *uname, size_t len)
{
    char name[BUTOS_UTS_LEN];

    if (!is_root())
        return -EPERM;
    if (len >= BUTOS_UTS_LEN)
        return -EINVAL;
    if (copy_from_user(name, uname, len))
        return -EFAULT;
    name[len] = '\0';
    strcpy(hostname, name);

    return 0;
}

static __noreturn void halt_forever(void)
{
    for (;;)
        __asm__ __volatile__ ("cli \n hlt");
}

long sys_reboot(int cmd, int arg)
{
    if (!is_root())
        return -EPERM;
    switch (cmd) {
    case BUTOS_RB_TEST_EXIT:
        vfs_shutdown();
        /* isa-debug-exit: QEMU exits with status (value << 1) | 1 */
        outl(0xf4, (uint32_t) arg & 0x7F);
        printk("isa-debug-exit not present, powering off\n");
        __attribute__((fallthrough));
    case BUTOS_RB_POWEROFF:
        vfs_shutdown();
        printk("Powering off\n");
        /* ACPI PM1a control of QEMU (piix4 and older machines, then q35) */
        outw(0x604, 0x2000);
        outw(0xB004, 0x2000);
        outw(0x4004, 0x3400);
        halt_forever();
    case BUTOS_RB_REBOOT:
        vfs_shutdown();
        printk("Rebooting\n");
        while (inb(0x64) & 0x02)
            ;
        outb(0x64, 0xFE);
        /* Still here: triple fault through an empty IDT */
        {
            struct { uint16_t limit; uint32_t base; } __packed empty = { 0, 0 };
            __asm__ __volatile__ ("lidt (%0) \n int3" : : "r"(&empty));
        }
        halt_forever();
    case BUTOS_RB_HALT:
        vfs_shutdown();
        printk("System halted\n");
        halt_forever();
    default:
        return -EINVAL;
    }
}

long sys_klog(char *ubuf, size_t size, int clear)
{
    char *buf;
    size_t n;
    long ret;

    if (clear && !is_root())
        return -EPERM;
    if (size > KLOG_SIZE)
        size = KLOG_SIZE;
    buf = kalloc(size ? size : 1);
    if (buf == NULL)
        return -ENOMEM;
    n = klog_read(buf, size, clear);
    ret = copy_to_user(ubuf, buf, n) ? -EFAULT : (long) n;
    kfree(buf);

    return ret;
}

long sys_meminfo(void *uinfo)
{
    struct butos_meminfo info;

    info.total_kb = pmm_total_frames() * 4;
    info.free_kb = pmm_free_frames() * 4;
    info.kheap_kb = kheap_used() / 1024;
    info.procs = proc_count();

    return copy_to_user(uinfo, &info, sizeof(info));
}

long sys_poll(void *ufds, unsigned int nfds, int timeout)
{
    struct pollfd *fds;
    uint32_t deadline = timeout > 0 ? ticks + ((uint32_t) timeout * BUTOS_HZ + 999) / 1000 : 0;
    uint32_t flags;
    long ret;

    if (nfds > POLL_MAX)
        return -EINVAL;
    fds = kalloc(sizeof(*fds) * (nfds ? nfds : 1));
    if (fds == NULL)
        return -ENOMEM;
    if (copy_from_user(fds, ufds, sizeof(*fds) * nfds)) {
        kfree(fds);
        return -EFAULT;
    }

    /* Interrupts stay off between the check and the sleep: devices change what
       is being polled, and their wakeup would be lost */
    flags = irq_save();
    for (;;) {
        int err;

        ret = 0;
        for (unsigned int i = 0; i < nfds; i++) {
            struct file *f;

            fds[i].revents = 0;
            if (fds[i].fd < 0)
                continue;
            f = fd_peek(fds[i].fd);
            if (f == NULL)
                fds[i].revents = POLLNVAL;
            else if (f->ops->poll != NULL)
                fds[i].revents = (short) f->ops->poll(f, fds[i].events);
            else
                fds[i].revents = fds[i].events & (POLLIN | POLLOUT);
            if (fds[i].revents)
                ret++;
        }
        if (ret > 0 || timeout == 0)
            break;
        if (timeout > 0 && (int32_t) (ticks - deadline) >= 0)
            break;
        err = sleep_on(&poll_wait, timeout > 0 ? deadline - ticks : 0);
        if (err == -EINTR) {
            ret = -EINTR;
            break;
        }
    }
    irq_restore(flags);
    if (ret >= 0 && copy_to_user(ufds, fds, sizeof(*fds) * nfds))
        ret = -EFAULT;
    kfree(fds);

    return ret;
}

long sys_getrandom(void *ubuf, size_t n, unsigned int flags)
{
    uint8_t buf[256];
    size_t done = 0;

    if (flags & ~3u)
        return -EINVAL;
    n = MIN(n, (size_t) 0x7FFFFFFF);
    while (done < n) {
        size_t chunk = MIN(n - done, sizeof(buf));

        random_bytes(buf, chunk);
        if (copy_to_user((uint8_t *) ubuf + done, buf, chunk))
            return done > 0 ? (long) done : -EFAULT;
        done += chunk;
    }
    memset(buf, 0, sizeof(buf));

    return (long) done;
}
