#include <fs/procfs.h>
#include <fs/vfs.h>
#include <fs/blk.h>
#include <drivers/tty.h>
#include <drivers/pci.h>
#include <drivers/usb/usb.h>
#include <proc/proc.h>
#include <proc/sched.h>
#include <net/net.h>
#include <arch/pit.h>
#include <mm/kheap.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <libs/print.h>
#include <libs/string.h>
#include <include/version.h>
#include <butos/errno.h>
#include <butos/dirent.h>
#include <butos/fcntl.h>
#include <butos/mount.h>
#include <stdarg.h>

#define TEXT_MAX        8192

/* Inode numbers: fixed nodes first, then PID_BASE + pid * PID_SPAN + kind */
#define ROOT_INO        1
#define SELF_INO        2
#define GLOBAL_INO      3
#define NET_DIR_INO     0x40
#define NET_INO         0x41
#define PID_BASE        0x100
#define PID_SPAN        128
#define FD_KIND         32
/* Root directory cookies of process entries: PID_COOKIE + pid */
#define PID_COOKIE      0x1000

enum pkind {
    K_ROOT, K_SELF, K_GLOBAL, K_NET_DIR, K_NET, K_PID_DIR, K_STATUS, K_CMDLINE, K_STAT, K_CWD, K_FD_DIR, K_FD,
};

enum gfile { G_MEMINFO, G_UPTIME, G_LOADAVG, G_MOUNTS, G_PARTITIONS, G_CPUINFO, G_VERSION, G_FILESYSTEMS, G_USB, G_STAT,
             G_PCI };

static const char *const global_names[] = {
    "meminfo", "uptime", "loadavg", "mounts", "partitions", "cpuinfo", "version", "filesystems",
    "usb", "stat", "pci",
};

/* Entries of a process directory, in order */
static const struct {
    const char *name;
    enum pkind kind;
} pid_entries[] = {
    { "status", K_STATUS }, { "stat", K_STAT }, { "cmdline", K_CMDLINE }, { "cwd", K_CWD }, { "fd", K_FD_DIR },
};

struct pnode {
    enum pkind kind;
    pid_t pid;
    int n;                      /* global file or descriptor number */
};

struct text {
    char *buf;
    size_t len;
};

static const struct vnode_ops procfs_vnode_ops;
static const struct vnode_ops procfs_magic_ops;
static struct pnode root_node = { K_ROOT, 0, 0 };

/* As the process looks like from outside: running if any of its threads is */
static const char *state_name(const struct process *p)
{
    switch (p->state) {
    case PROC_STOPPED:
        return "T (stopped)";
    case PROC_ZOMBIE:
        return "Z (zombie)";
    case PROC_DEAD:
        return "X (dead)";
    default:
        break;
    }
    for (struct thread *t = p->threads; t != NULL; t = t->next)
        if (t->state == THREAD_RUNNING || t->state == THREAD_READY)
            return "R (running)";

    return "S (sleeping)";
}

static struct process *live_process(pid_t pid)
{
    struct process *p = proc_find(pid);

    return p != NULL && p->state != PROC_DEAD ? p : NULL;
}

static mode_t kind_mode(enum pkind kind)
{
    switch (kind) {
    case K_ROOT:
    case K_NET_DIR:
    case K_PID_DIR:
        return S_IFDIR | 0555;
    case K_FD_DIR:
        return S_IFDIR | 0500;
    case K_SELF:
    case K_CWD:
        return S_IFLNK | 0777;
    case K_FD:
        return S_IFLNK | 0700;
    default:
        return S_IFREG | 0444;
    }
}

static uint32_t node_ino(enum pkind kind, pid_t pid, int n)
{
    switch (kind) {
    case K_ROOT:
        return ROOT_INO;
    case K_SELF:
        return SELF_INO;
    case K_GLOBAL:
        return GLOBAL_INO + (uint32_t) n;
    case K_NET_DIR:
        return NET_DIR_INO;
    case K_NET:
        return NET_INO + (uint32_t) n;
    case K_FD:
        return PID_BASE + (uint32_t) pid * PID_SPAN + FD_KIND + (uint32_t) n;
    default:
        return PID_BASE + (uint32_t) pid * PID_SPAN + (uint32_t) kind;
    }
}

static int get_node(struct mount *m, enum pkind kind, pid_t pid, int n, struct vnode **out)
{
    uint32_t ino = node_ino(kind, pid, n);
    struct vnode *vp = vnode_find(m, ino);
    struct pnode *pn;

    if (vp == NULL) {
        pn = kalloc(sizeof(*pn));
        if (pn == NULL)
            return -ENOMEM;
        pn->kind = kind;
        pn->pid = pid;
        pn->n = n;
        /* cwd and fd/<n> are magic links: path walks go to the object itself */
        vp = vnode_new(m, ino, kind_mode(kind), (kind == K_CWD || kind == K_FD) ? &procfs_magic_ops
                                                                                 : &procfs_vnode_ops, pn);
        if (vp == NULL) {
            kfree(pn);
            return -ENOMEM;
        }
    }
    if (kind >= K_PID_DIR)
        vp->uid = vp->gid = 0;
    if (kind >= K_PID_DIR && live_process(pid) != NULL) {
        vp->uid = proc_owner(live_process(pid));
        vp->gid = vp->uid == 0 ? 0 : live_process(pid)->cred.egid;
    }
    *out = vp;

    return 0;
}

static int parse_num(const char *s, int max, int *out)
{
    int v = 0;

    if (*s == '\0' || (s[0] == '0' && s[1] != '\0'))
        return -1;
    for (; *s; s++) {
        if (*s < '0' || *s > '9' || v > max / 10)
            return -1;
        v = v * 10 + (*s - '0');
    }
    if (v > max)
        return -1;
    *out = v;

    return 0;
}

/* ---- lookup and listing ---- */

static int procfs_lookup(struct vnode *dir, const char *name, struct vnode **out)
{
    struct pnode *d = dir->priv;
    struct process *p;
    int n;

    switch (d->kind) {
    case K_ROOT:
        if (!strcmp(name, "self"))
            return get_node(dir->mnt, K_SELF, 0, 0, out);
        if (!strcmp(name, "net"))
            return get_node(dir->mnt, K_NET_DIR, 0, 0, out);
        for (size_t i = 0; i < ARR_SIZE(global_names); i++)
            if (!strcmp(name, global_names[i]))
                return get_node(dir->mnt, K_GLOBAL, 0, (int) i, out);
        if (parse_num(name, 0x7FFFFF, &n) || live_process(n) == NULL)
            return -ENOENT;
        return get_node(dir->mnt, K_PID_DIR, n, 0, out);
    case K_NET_DIR:
        if (!strcmp(name, ".."))
            return get_node(dir->mnt, K_ROOT, 0, 0, out);
        for (int i = 0; i < NET_PROC_COUNT; i++)
            if (!strcmp(name, net_proc_names[i]))
                return get_node(dir->mnt, K_NET, 0, i, out);
        return -ENOENT;
    case K_PID_DIR:
        if (!strcmp(name, ".."))
            return get_node(dir->mnt, K_ROOT, 0, 0, out);
        if (live_process(d->pid) == NULL)
            return -ENOENT;
        for (size_t i = 0; i < ARR_SIZE(pid_entries); i++)
            if (!strcmp(name, pid_entries[i].name))
                return get_node(dir->mnt, pid_entries[i].kind, d->pid, 0, out);
        return -ENOENT;
    case K_FD_DIR:
        if (!strcmp(name, ".."))
            return get_node(dir->mnt, K_PID_DIR, d->pid, 0, out);
        p = live_process(d->pid);
        if (p == NULL || parse_num(name, OPEN_MAX - 1, &n) || p->fds.files[n] == NULL)
            return -ENOENT;
        return get_node(dir->mnt, K_FD, d->pid, n, out);
    default:
        return -ENOTDIR;
    }
}

static int procfs_readdir(struct vnode *dir, off_t *pos, filldir_t fill, void *ctx)
{
    struct pnode *d = dir->priv;
    struct process *p;

    switch (d->kind) {
    case K_ROOT: {
        size_t fixed = ARR_SIZE(global_names) + 2;

        /* self, net and the global files, then the processes in pid order */
        for (size_t i = (size_t) (*pos - 2); *pos < PID_COOKIE && i < fixed; i++) {
            const char *name = i == 0 ? "self" : i == 1 ? "net" : global_names[i - 2];
            uint32_t ino = i == 0 ? SELF_INO : i == 1 ? NET_DIR_INO : GLOBAL_INO + (uint32_t) (i - 2);

            if (fill(ctx, name, ino, i == 0 ? DT_LNK : i == 1 ? DT_DIR : DT_REG, (off_t) i + 3))
                return 0;
            *pos = (off_t) i + 3;
        }
        if (*pos < PID_COOKIE)
            *pos = PID_COOKIE;
        for (;;) {
            struct process *best = NULL;
            char name[12];

            for (struct process *q = proc_list; q != NULL; q = q->next_all)
                if (q->state != PROC_DEAD && q->pid > 0 && q->pid >= *pos - PID_COOKIE &&
                    (best == NULL || q->pid < best->pid))
                    best = q;
            if (best == NULL)
                return 0;
            ksnprintf(name, sizeof(name), "%d", best->pid);
            if (fill(ctx, name, node_ino(K_PID_DIR, best->pid, 0), DT_DIR, PID_COOKIE + best->pid + 1))
                return 0;
            *pos = PID_COOKIE + best->pid + 1;
        }
    }
    case K_NET_DIR:
        for (int i = (int) (*pos - 2); i < NET_PROC_COUNT; i++) {
            if (fill(ctx, net_proc_names[i], NET_INO + (uint32_t) i, DT_REG, (off_t) i + 3))
                return 0;
            *pos = (off_t) i + 3;
        }
        return 0;
    case K_PID_DIR:
        if (live_process(d->pid) == NULL)
            return 0;
        for (size_t i = (size_t) (*pos - 2); i < ARR_SIZE(pid_entries); i++) {
            enum pkind kind = pid_entries[i].kind;

            if (fill(ctx, pid_entries[i].name, node_ino(kind, d->pid, 0), mode_to_dtype(kind_mode(kind)),
                     (off_t) i + 3))
                return 0;
            *pos = (off_t) i + 3;
        }
        return 0;
    case K_FD_DIR:
        p = live_process(d->pid);
        for (int fd = (int) (*pos - 2); p != NULL && fd < OPEN_MAX; fd++) {
            char name[12];

            if (p->fds.files[fd] == NULL)
                continue;
            ksnprintf(name, sizeof(name), "%d", fd);
            if (fill(ctx, name, node_ino(K_FD, d->pid, fd), DT_LNK, (off_t) fd + 3))
                return 0;
            *pos = (off_t) fd + 3;
        }
        return 0;
    default:
        return -ENOTDIR;
    }
}

/* Descriptors and working directories are nobody else's business */
static int procfs_permission(struct vnode *vp, int mask)
{
    struct pnode *n = vp->priv;
    struct process *p;

    if (n->kind == K_CWD || n->kind == K_FD_DIR || n->kind == K_FD) {
        p = live_process(n->pid);
        return p != NULL && may_inspect(p) ? 0 : -EACCES;
    }

    /* Even the superuser only reads */
    return (mask & W_OK) || ((mask & X_OK) && !S_ISDIR(vp->mode)) ? -EACCES : 0;
}

/* ---- links ---- */

static struct file *fd_file(struct pnode *n)
{
    struct process *p = live_process(n->pid);

    return p != NULL && n->n < OPEN_MAX ? p->fds.files[n->n] : NULL;
}

static int procfs_readlink(struct vnode *vp, char *buf, size_t size)
{
    struct pnode *n = vp->priv;
    char *tmp = kalloc(PATH_MAX);
    struct process *p;
    struct vnode *cwd;
    struct file *f;
    int err = 0;
    size_t len;

    if (tmp == NULL)
        return -ENOMEM;
    if (n->kind != K_SELF)
        err = procfs_permission(vp, R_OK);
    if (err) {
        kfree(tmp);
        return err;
    }
    switch (n->kind) {
    case K_SELF:
        ksnprintf(tmp, PATH_MAX, "%d", current->pid);
        break;
    case K_CWD:
        p = live_process(n->pid);
        if (p == NULL) {
            err = -ENOENT;
            break;
        }
        cwd = vfs_cwd(p);
        err = vfs_path_of(cwd, tmp, PATH_MAX);
        err = err < 0 ? err : 0;
        vnode_put(cwd);
        break;
    case K_FD:
        f = fd_file(n);
        if (f == NULL) {
            err = -ENOENT;
        } else if (f->vnode != NULL && S_ISDIR(f->vnode->mode)) {
            err = vfs_path_of(f->vnode, tmp, PATH_MAX);
            err = err < 0 ? err : 0;
        } else if (f->path != NULL) {
            strncpy(tmp, f->path, PATH_MAX - 1);
            tmp[PATH_MAX - 1] = '\0';
        } else {
            ksnprintf(tmp, PATH_MAX, "%s:[%u]", S_ISFIFO(f->mode) ? "pipe" :
                                                S_ISSOCK(f->mode) ? "socket" : "anon_inode",
                      (unsigned) ((uintptr_t) f >> 4));
        }
        break;
    default:
        err = -EINVAL;
    }
    if (err) {
        kfree(tmp);
        return err;
    }
    len = MIN(size, strlen(tmp));
    memcpy(buf, tmp, len);
    kfree(tmp);

    return (int) len;
}

static int procfs_follow(struct vnode *vp, struct vnode **out, struct file **fout)
{
    struct pnode *n = vp->priv;
    struct process *p;
    struct file *f;
    int err = procfs_permission(vp, R_OK);

    if (err)
        return err;
    if (n->kind == K_CWD) {
        p = live_process(n->pid);
        if (p == NULL)
            return -ENOENT;
        *out = vfs_cwd(p);
        return 0;
    }
    f = fd_file(n);
    if (f == NULL)
        return -ENOENT;
    if (f->vnode != NULL)
        *out = vnode_get(f->vnode);
    else
        *fout = file_get(f);

    return 0;
}

/* ---- text files ---- */

/* Appends to a struct text (a net_print_t too, hence the void pointer) */
static void add(void *ctx, const char *fmt, ...)
{
    struct text *t = ctx;
    va_list list;

    va_start(list, fmt);
    t->len += (size_t) kvsnprintf(t->buf + t->len, TEXT_MAX - t->len, fmt, list);
    va_end(list);
    if (t->len >= TEXT_MAX)
        t->len = TEXT_MAX - 1;
}

static void cpuid(uint32_t leaf, uint32_t r[4])
{
    __asm__ __volatile__("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(0));
}

static void gen_cpuinfo(struct text *t)
{
    static const char *const edx_flags[32] = {
        "fpu", "vme", "de", "pse", "tsc", "msr", "pae", "mce", "cx8", "apic", NULL, "sep", "mtrr", "pge",
        "mca", "cmov", "pat", "pse36", "pn", "clflush", NULL, "dts", "acpi", "mmx", "fxsr", "sse", "sse2",
        "ss", "ht", "tm", "ia64", "pbe",
    };
    static const char *const ecx_flags[32] = {
        "pni", "pclmulqdq", "dtes64", "monitor", "ds_cpl", "vmx", "smx", "est", "tm2", "ssse3", "cid",
        "sdbg", "fma", "cx16", "xtpr", "pdcm", NULL, "pcid", "dca", "sse4_1", "sse4_2", "x2apic", "movbe",
        "popcnt", "tsc_deadline_timer", "aes", "xsave", "osxsave", "avx", "f16c", "rdrand", "hypervisor",
    };
    uint32_t r[4], max, ext;
    char vendor[13], model[49];

    cpuid(0, r);
    max = r[0];
    memcpy(vendor, &r[1], 4);
    memcpy(vendor + 4, &r[3], 4);
    memcpy(vendor + 8, &r[2], 4);
    vendor[12] = '\0';
    strcpy(model, "unknown");
    cpuid(0x80000000, r);
    ext = r[0];
    if (ext >= 0x80000004 && ext < 0x80000100) {
        for (uint32_t i = 0; i < 3; i++) {
            cpuid(0x80000002 + i, r);
            memcpy(model + i * 16, r, 16);
        }
        model[48] = '\0';
    }
    add(t, "processor\t: 0\nvendor_id\t: %s\n", vendor);
    if (max >= 1) {
        uint32_t family, mod;

        cpuid(1, r);
        family = (r[0] >> 8) & 15;
        mod = (r[0] >> 4) & 15;
        if (family == 15)
            family += (r[0] >> 20) & 0xFF;
        if (family == 6 || family >= 15)
            mod |= ((r[0] >> 16) & 15) << 4;
        add(t, "cpu family\t: %u\nmodel\t\t: %u\nmodel name\t: %s\nstepping\t: %u\n", family, mod, model,
            r[0] & 15);
        add(t, "flags\t\t:");
        for (int i = 0; i < 32; i++)
            if ((r[3] & (1u << i)) && edx_flags[i] != NULL)
                add(t, " %s", edx_flags[i]);
        for (int i = 0; i < 32; i++)
            if ((r[2] & (1u << i)) && ecx_flags[i] != NULL)
                add(t, " %s", ecx_flags[i]);
        add(t, "\n");
    }
    add(t, "\n");
}

static void gen_mounts(struct text *t)
{
    char *path = kalloc(PATH_MAX);

    if (path == NULL)
        return;
    for (struct mount *m = mount_list; m != NULL; m = m->next) {
        if (m->covered == NULL)
            strcpy(path, "/");
        else if (vfs_path_of(m->covered, path, PATH_MAX) < 0)
            continue;
        add(t, "%s %s %s %s%s 0 0\n", m->source, path, m->type->name, (m->flags & MS_RDONLY) ? "ro" : "rw",
            (m->flags & MS_NOSUID) ? ",nosuid" : "");
    }
    kfree(path);
}

static unsigned count_threads(int runnable_only)
{
    unsigned n = 0;

    for (struct process *p = proc_list; p != NULL; p = p->next_all) {
        if (p->state == PROC_DEAD || p->state == PROC_ZOMBIE || p->pid == 0)
            continue;
        for (struct thread *t = p->threads; t != NULL; t = t->next)
            if (!runnable_only || t->state == THREAD_RUNNING || t->state == THREAD_READY)
                n++;
    }

    return n;
}

static pid_t last_pid(void)
{
    pid_t max = 0;

    for (struct process *p = proc_list; p != NULL; p = p->next_all)
        if (p->pid > max)
            max = p->pid;

    return max;
}

/* One line for each device: controller-port.port..., speed, vendor:product, drivers, name */
static void gen_usb(struct usb_dev *dev, void *arg)
{
    static const char *const speeds[] = { "low", "full", "high", "super" };
    struct text *t = arg;

    add(t, "%d-%d", dev->hc->number, dev->root_port);
    for (int i = 0; i < dev->depth; i++)
        add(t, ".%u", (dev->route >> (4 * i)) & 0xF);
    add(t, "\t%s\t%04x:%04x\t", speeds[dev->speed], dev->desc.vendor, dev->desc.product);
    for (int i = 0; i < dev->nifaces; i++)
        add(t, "%s%s", i > 0 ? "," : "", dev->ifaces[i].driver->name);
    add(t, "%s\t%s\n", dev->nifaces == 0 ? "-" : "", dev->name);
}

/* One line for each function: address, class with its interface, vendor:device, revision, vendor:device
   of the board, IRQ (- without), then the base address registers that aren't 0, as "number=value" */
static void gen_pci(const struct pci_func *f, void *arg)
{
    struct text *t = arg;
    uint32_t class = pci_func_read(f, REG2_OFFSET), irq = pci_func_read(f, REG15_OFFSET);
    int type = (pci_func_read(f, REG3_OFFSET) >> 16) & 0x7F;
    /* A bridge has only two base addresses, and the board elsewhere */
    uint32_t board = type == 0 ? pci_func_read(f, 0x2C) : 0;
    int bars = type == 0 ? 6 : type == 1 ? 2 : 0;

    add(t, "%02x:%02x.%u\t%06x\t%04x:%04x\t%02x\t%04x:%04x\t", f->bus, f->device, f->function, class >> 8,
        f->vendor_id, f->device_id, class & 0xFF, board & 0xFFFF, board >> 16);
    if ((irq & 0xFF00) != 0 && (irq & 0xFF) != 0 && (irq & 0xFF) != 0xFF)
        add(t, "%u", (unsigned) (irq & 0xFF));
    else
        add(t, "-");
    for (int i = 0; i < bars; i++) {
        uint32_t bar = pci_func_read(f, (uint8_t) (BAR0_OFFSET + i * 4));

        if (bar != 0)
            add(t, "\t%d=%08x", i, bar);
    }
    add(t, "\n");
}

static void gen_global(struct text *t, int which)
{
    uint32_t now = ticks;

    switch (which) {
    case G_MEMINFO: {
        unsigned total = (unsigned) (pmm_total_frames() * 4), free = (unsigned) (pmm_free_frames() * 4);

        add(t, "MemTotal:       %8u kB\nMemFree:        %8u kB\nMemAvailable:   %8u kB\n", total, free, free);
        add(t, "Buffers:        %8u kB\nCached:         %8u kB\n", 0u, 0u);
        add(t, "SwapTotal:      %8u kB\nSwapFree:       %8u kB\n", 0u, 0u);
        add(t, "KernelHeap:     %8u kB\n", (unsigned) (kheap_used() / 1024));
        break;
    }
    case G_UPTIME: {
        uint32_t idle = 0;

        for (struct process *p = proc_list; p != NULL; p = p->next_all)
            if (p->pid == 0)
                idle = p->stime + p->utime;
        add(t, "%u.%02u %u.%02u\n", now / BUTOS_HZ, now % BUTOS_HZ, idle / BUTOS_HZ, idle % BUTOS_HZ);
        break;
    }
    case G_LOADAVG:
        add(t, "0.00 0.00 0.00 %u/%u %d\n", count_threads(1), count_threads(0), last_pid());
        break;
    case G_MOUNTS:
        gen_mounts(t);
        break;
    case G_PARTITIONS:
        add(t, "major minor  #blocks  name\n\n");
        for (int i = 0; i < BLK_MAX; i++) {
            struct blk_device *b = blk_at(i);

            if (b->present)
                add(t, "%4u  %7u %10u %s\n", b->rdev >> 8, b->rdev & 0xFF, b->sectors / 2, b->name);
        }
        break;
    case G_CPUINFO:
        gen_cpuinfo(t);
        break;
    case G_VERSION:
        add(t, "%s version %s (i686-elf-gcc) %s\n", BUTOS_SYSNAME, BUTOS_RELEASE, BUTOS_VERSION);
        break;
    case G_FILESYSTEMS:
        add(t, "\tvfat\nnodev\ttmpfs\nnodev\tprocfs\nnodev\tdevfs\n");
        break;
    case G_STAT:
        for (int i = 0; i < 2; i++)
            add(t, "%s %u 0 %u %u 0 0 0 0 0 0\n", i == 0 ? "cpu " : "cpu0", cpu_ticks[CPU_USER],
                cpu_ticks[CPU_SYSTEM], cpu_ticks[CPU_IDLE]);
        add(t, "btime %u\nprocesses %d\nprocs_running %u\nprocs_blocked 0\n",
            (unsigned) time_now() - now / BUTOS_HZ, last_pid(), count_threads(1));
        break;
    case G_USB:
        usb_for_each(gen_usb, t);
        break;
    case G_PCI:
        pci_for_each(gen_pci, t);
        break;
    default:
        break;
    }
}

static int gen_process(struct text *t, struct pnode *n)
{
    struct process *p = live_process(n->pid);
    struct vnode *vp;
    char *cwd;

    if (p == NULL)
        return -ESRCH;
    switch (n->kind) {
    case K_STATUS:
        cwd = may_inspect(p) ? kalloc(PATH_MAX) : NULL;
        if (cwd != NULL) {
            vp = vfs_cwd(p);
            if (vfs_path_of(vp, cwd, PATH_MAX) < 0)
                strcpy(cwd, "?");
            vnode_put(vp);
        }
        add(t, "Name:\t%s\nUmask:\t%04o\nState:\t%s\n", p->name, p->umask, state_name(p));
        add(t, "Tgid:\t%d\nPid:\t%d\nPPid:\t%d\n", p->pid, p->pid, p->parent ? p->parent->pid : 0);
        add(t, "Pgid:\t%d\nSid:\t%d\n", p->pgid, p->sid);
        /* The fourth one is the user of file accesses on Linux */
        add(t, "Uid:\t%u\t%u\t%u\t%u\n", p->cred.uid, p->cred.euid, p->cred.suid, p->cred.euid);
        add(t, "Gid:\t%u\t%u\t%u\t%u\nGroups:\t", p->cred.gid, p->cred.egid, p->cred.sgid, p->cred.egid);
        for (int i = 0; i < p->cred.ngroups; i++)
            add(t, "%u ", p->cred.groups[i]);
        add(t, "\n");
        add(t, "Tty:\t%s\nCwd:\t%s\n", p->ctty != NULL ? p->ctty->name : "?", cwd != NULL ? cwd : "?");
        add(t, "VmRSS:\t%u kB\n", p->mm ? (unsigned) (p->mm->resident * 4) : 0);
        {
            uint32_t ign = 0, cgt = 0;

            for (int sig = 1; sig < BUTOS_NSIG; sig++) {
                if (p->sigactions[sig].sa_handler == BUTOS_SIG_IGN)
                    ign |= BUTOS_SIGMASK(sig);
                else if (p->sigactions[sig].sa_handler != BUTOS_SIG_DFL)
                    cgt |= BUTOS_SIGMASK(sig);
            }
            add(t, "SigPnd:\t%08x\nSigBlk:\t%08x\nSigIgn:\t%08x\nSigCgt:\t%08x\n",
                p->pending, p->threads != NULL ? p->threads->blocked : 0, ign, cgt);
        }
        add(t, "Threads:\t%d\n", p->nthreads);
        add(t, "Utime:\t%u\nStime:\t%u\n", p->utime, p->stime);
        kfree(cwd);
        break;
    case K_STAT: {
        unsigned tty_nr = 0;
        pid_t tpgid = -1;

        if (p->ctty != NULL) {
            tty_nr = p->ctty->rdev;
            tpgid = p->ctty->pgrp;
        }
        add(t, "%d (%s) %c %d %d %d %u %d 0 0 0 0 0 %u %u %u %u 20 0 %d 0 %u %u %u\n", p->pid, p->name,
            state_name(p)[0], p->parent ? p->parent->pid : 0, p->pgid, p->sid, tty_nr, tpgid,
            p->utime, p->stime, p->cutime, p->cstime, p->nthreads, p->start_tick,
            p->mm ? (unsigned) (p->mm->resident * 4096) : 0u, p->mm ? (unsigned) p->mm->resident : 0u);
        break;
    }
    case K_CMDLINE:
        if (p->cmdline != NULL) {
            t->len = MIN(p->cmdline_len, (size_t) TEXT_MAX);
            memcpy(t->buf, p->cmdline, t->len);
        }
        break;
    default:
        break;
    }

    return 0;
}

static int procfs_open(struct vnode *vp, struct file *f)
{
    struct pnode *n = vp->priv;
    struct text *t;
    int err = 0;

    if (!S_ISREG(vp->mode))
        return 0;
    t = kcalloc(1, sizeof(*t));
    if (t == NULL)
        return -ENOMEM;
    t->buf = kalloc(TEXT_MAX);
    if (t->buf == NULL) {
        kfree(t);
        return -ENOMEM;
    }
    if (n->kind == K_GLOBAL)
        gen_global(t, n->n);
    else if (n->kind == K_NET)
        net_proc_show(n->n, add, t);
    else
        err = gen_process(t, n);
    if (err) {
        kfree(t->buf);
        kfree(t);
        return err;
    }
    f->priv = t;

    return 0;
}

static void procfs_close(struct vnode *vp, struct file *f)
{
    struct text *t = f->priv;

    (void) vp;
    if (t != NULL) {
        kfree(t->buf);
        kfree(t);
        f->priv = NULL;
    }
}

static ssize_t procfs_read(struct vnode *vp, struct file *f, void *buf, size_t n, off_t off)
{
    struct text *t = f != NULL ? f->priv : NULL;

    (void) vp;
    if (t == NULL)
        return -EINVAL;
    if ((size_t) off >= t->len)
        return 0;
    n = MIN(n, t->len - (size_t) off);
    memcpy(buf, t->buf + off, n);

    return (ssize_t) n;
}

static int procfs_getattr(struct vnode *vp, struct stat *st)
{
    struct pnode *n = vp->priv;
    struct process *p = n->kind >= K_PID_DIR ? live_process(n->pid) : NULL;
    uint32_t boot = time_now() - ticks / BUTOS_HZ;
    uint32_t when = p != NULL ? boot + p->start_tick / BUTOS_HZ : boot;

    st->st_mode = vp->mode;
    st->st_nlink = S_ISDIR(vp->mode) ? 2 : 1;
    st->st_blksize = 1024;
    st->st_atime = st->st_mtime = st->st_ctime = (__b_time_t) when;

    return 0;
}

static void procfs_inactive(struct vnode *vp)
{
    if (vp->priv != &root_node)
        kfree(vp->priv);
}

static const struct vnode_ops procfs_vnode_ops = {
    .lookup = procfs_lookup,
    .readdir = procfs_readdir,
    .readlink = procfs_readlink,
    .read = procfs_read,
    .getattr = procfs_getattr,
    .permission = procfs_permission,
    .open = procfs_open,
    .close = procfs_close,
    .inactive = procfs_inactive,
};

static const struct vnode_ops procfs_magic_ops = {
    .readlink = procfs_readlink,
    .follow = procfs_follow,
    .getattr = procfs_getattr,
    .permission = procfs_permission,
    .inactive = procfs_inactive,
};

static int procfs_mount(struct mount *m, const char *source, const void *data)
{
    (void) source;
    (void) data;
    m->root = vnode_new(m, ROOT_INO, S_IFDIR | 0555, &procfs_vnode_ops, &root_node);

    return m->root == NULL ? -ENOMEM : 0;
}

const struct fs_type procfs_fs_type = {
    .name = "procfs",
    .mount = procfs_mount,
};
