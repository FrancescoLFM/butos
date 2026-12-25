#include <fs/procfs.h>
#include <fs/vfs.h>
#include <proc/proc.h>
#include <arch/pit.h>
#include <mm/kheap.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <libs/print.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/dirent.h>
#include <butos/poll.h>

#define PROCFS_TEXT_MAX     4096

enum proc_node { NODE_ROOT, NODE_PID_DIR, NODE_STATUS, NODE_CMDLINE, NODE_MEMINFO, NODE_UPTIME };

struct procfs_path {
    enum proc_node node;
    pid_t pid;
};

struct procfs_text {
    char *buf;
    size_t len;
};

static const char *state_names[] = {
    "R (running)", "R (ready)", "S (sleeping)", "T (stopped)", "Z (zombie)", "X (dead)",
};

static int parse_pid(const char *s, size_t len, pid_t *out)
{
    pid_t pid = 0;

    if (len == 0 || len > 6)
        return -1;
    for (size_t i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9')
            return -1;
        pid = pid * 10 + (s[i] - '0');
    }
    *out = pid;

    return 0;
}

static int procfs_parse(const char *path, struct procfs_path *out)
{
    const char *p = path + strlen(PROCFS_ROOT);
    const char *comp;
    size_t len;

    if (*p == '\0') {
        out->node = NODE_ROOT;
        return 0;
    }
    comp = ++p;
    while (*p && *p != '/')
        p++;
    len = (size_t) (p - comp);

    if (len == 7 && !strncmp(comp, "meminfo", 7) && *p == '\0') {
        out->node = NODE_MEMINFO;
        return 0;
    }
    if (len == 6 && !strncmp(comp, "uptime", 6) && *p == '\0') {
        out->node = NODE_UPTIME;
        return 0;
    }
    if (len == 4 && !strncmp(comp, "self", 4))
        out->pid = current->pid;
    else if (parse_pid(comp, len, &out->pid))
        return -ENOENT;
    if (proc_find(out->pid) == NULL)
        return -ENOENT;

    if (*p == '\0') {
        out->node = NODE_PID_DIR;
        return 0;
    }
    p++;
    if (!strcmp(p, "status"))
        out->node = NODE_STATUS;
    else if (!strcmp(p, "cmdline"))
        out->node = NODE_CMDLINE;
    else
        return -ENOENT;

    return 0;
}

static void text_add(struct procfs_text *t, const char *fmt, ...)
{
    va_list list;

    va_start(list, fmt);
    t->len += (size_t) kvsnprintf(t->buf + t->len, PROCFS_TEXT_MAX - t->len, fmt, list);
    va_end(list);
    if (t->len >= PROCFS_TEXT_MAX)
        t->len = PROCFS_TEXT_MAX - 1;
}

static int procfs_generate(struct procfs_path *pp, struct procfs_text *t)
{
    struct process *p = proc_find(pp->pid);

    t->buf = kalloc(PROCFS_TEXT_MAX);
    t->len = 0;
    if (t->buf == NULL)
        return -ENOMEM;

    switch (pp->node) {
    case NODE_STATUS:
        text_add(t, "Name:\t%s\n", p->name);
        text_add(t, "State:\t%s\n", state_names[p->state]);
        text_add(t, "Pid:\t%d\n", p->pid);
        text_add(t, "PPid:\t%d\n", p->parent ? p->parent->pid : 0);
        text_add(t, "Pgid:\t%d\n", p->pgid);
        text_add(t, "Sid:\t%d\n", p->sid);
        text_add(t, "Cwd:\t%s\n", p->cwd);
        text_add(t, "SigPnd:\t%08x\n", p->pending);
        text_add(t, "SigBlk:\t%08x\n", p->blocked);
        text_add(t, "VmRSS:\t%u kB\n", p->mm ? (unsigned) (p->mm->resident * 4) : 0);
        text_add(t, "Utime:\t%u\n", p->utime);
        text_add(t, "Stime:\t%u\n", p->stime);
        break;
    case NODE_CMDLINE:
        if (p->cmdline != NULL) {
            t->len = MIN(p->cmdline_len, PROCFS_TEXT_MAX);
            memcpy(t->buf, p->cmdline, t->len);
        }
        break;
    case NODE_MEMINFO:
        text_add(t, "MemTotal:\t%u kB\n", (unsigned) (pmm_total_frames() * 4));
        text_add(t, "MemFree:\t%u kB\n", (unsigned) (pmm_free_frames() * 4));
        text_add(t, "KernelHeap:\t%u kB\n", (unsigned) (kheap_used() / 1024));
        break;
    case NODE_UPTIME:
        text_add(t, "%u.%02u\n", ticks / BUTOS_HZ, ticks % BUTOS_HZ);
        break;
    default:
        break;
    }

    return 0;
}

static ssize_t procfs_read(struct file *f, void *buf, size_t n, off_t *pos)
{
    struct procfs_text *t = f->priv;

    if (*pos < 0 || (size_t) *pos >= t->len)
        return 0;
    n = MIN(n, t->len - (size_t) *pos);
    memcpy(buf, t->buf + *pos, n);
    *pos += (off_t) n;

    return (ssize_t) n;
}

static int procfs_fstat(struct file *f, struct stat *st)
{
    struct procfs_text *t = f->priv;
    int err = procfs_stat(f->path, st);

    if (err == 0 && t != NULL && S_ISREG(st->st_mode))
        st->st_size = (off_t) t->len;

    return err;
}

static void procfs_close(struct file *f)
{
    struct procfs_text *t = f->priv;

    if (t != NULL) {
        kfree(t->buf);
        kfree(t);
    }
}

static int procfs_poll(struct file *f, int events)
{
    (void) f;
    return events & POLLIN;
}

static const struct file_ops procfs_file_ops = {
    .read = procfs_read,
    .poll = procfs_poll,
    .stat = procfs_fstat,
    .close = procfs_close,
};

static int procfs_getdents(struct file *f, void *buf, size_t n)
{
    struct procfs_path pp;
    size_t used = 0;
    uint32_t index = (uint32_t) f->offset;
    int at_end = 0;

    if (procfs_parse(f->path, &pp))
        return -ENOENT;
    for (;;) {
        char name[16];
        unsigned char type = DT_DIR;

        if (index == 0) {
            strcpy(name, ".");
        } else if (index == 1) {
            strcpy(name, "..");
        } else if (pp.node == NODE_PID_DIR) {
            if (index > 3) {
                at_end = 1;
                break;
            }
            strcpy(name, index == 2 ? "status" : "cmdline");
            type = DT_REG;
        } else if (index <= 4) {
            strcpy(name, index == 2 ? "self" : index == 3 ? "meminfo" : "uptime");
            type = index == 2 ? DT_DIR : DT_REG;
        } else {
            /* Processes in pid order: the n-th smallest pid */
            uint32_t want = index - 5, k = 0;
            pid_t last = 0;
            struct process *best = NULL;

            for (k = 0; k <= want; k++) {
                best = NULL;
                for (struct process *p = proc_list; p != NULL; p = p->next_all)
                    if (p->pid > last && p->state != PROC_DEAD && (best == NULL || p->pid < best->pid))
                        best = p;
                if (best == NULL)
                    break;
                last = best->pid;
            }
            if (best == NULL) {
                at_end = 1;
                break;
            }
            ksnprintf(name, sizeof(name), "%d", best->pid);
        }
        if (dirent_emit(buf, n, &used, index + 1, index + 1, type, name))
            break;
        index++;
    }
    f->offset = (off_t) index;
    if (used == 0 && !at_end)
        return -EINVAL;

    return (int) used;
}

static const struct file_ops procfs_dir_ops = {
    .getdents = procfs_getdents,
    .stat = procfs_fstat,
};

int procfs_open(const char *path, int flags, struct file **out)
{
    struct procfs_path pp;
    struct procfs_text *t;
    struct file *f;
    int err;

    if (procfs_parse(path, &pp))
        return (flags & O_CREAT) ? -EACCES : -ENOENT;
    if ((flags & O_ACCMODE) != O_RDONLY)
        return pp.node == NODE_ROOT || pp.node == NODE_PID_DIR ? -EISDIR : -EACCES;

    if (pp.node == NODE_ROOT || pp.node == NODE_PID_DIR) {
        f = file_alloc(&procfs_dir_ops, flags, S_IFDIR | 0555, NULL, path);
    } else {
        if (flags & O_DIRECTORY)
            return -ENOTDIR;
        t = kcalloc(1, sizeof(*t));
        if (t == NULL)
            return -ENOMEM;
        err = procfs_generate(&pp, t);
        if (err) {
            kfree(t);
            return err;
        }
        f = file_alloc(&procfs_file_ops, flags, S_IFREG | 0444, t, path);
        if (f == NULL) {
            kfree(t->buf);
            kfree(t);
        }
    }
    if (f == NULL)
        return -ENOMEM;
    *out = f;

    return 0;
}

int procfs_stat(const char *path, struct stat *st)
{
    struct procfs_path pp;

    if (procfs_parse(path, &pp))
        return -ENOENT;
    memset(st, 0, sizeof(*st));
    st->st_dev = 3;
    st->st_ino = (__b_ino_t) (pp.pid * 16 + pp.node + 1);
    st->st_nlink = 1;
    st->st_blksize = 1024;
    if (pp.node == NODE_ROOT || pp.node == NODE_PID_DIR) {
        st->st_mode = S_IFDIR | 0555;
        st->st_nlink = 2;
    } else {
        st->st_mode = S_IFREG | 0444;
    }

    return 0;
}
