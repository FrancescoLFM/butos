/*
 * FAT32 backend of the interim VFS: wraps the FAT32 code (dir.c, file.c,
 * table.c, cache.c) behind struct file_ops. Names are 8.3 only.
 */

#include <fs/fat32/vfat.h>
#include <fs/vfs.h>
#include <proc/proc.h>
#include <arch/pit.h>
#include <drivers/rtc.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/dirent.h>

#define ATTR_READONLY   0x01
#define ATTR_VOLUME     0x08

/* Regular file opened through a struct file */
struct vfat_file {
    file_t *ft;
    int dirty;
    struct vfat_file *next;
};

static fat_fs_t *rootfs;
static struct vfat_file *open_files;

void vfat_mount(fat_fs_t *fs)
{
    rootfs = fs;
}

static int short_name_char_valid(char c)
{
    const char *invalid = "\"*+,./:;<=>?[\\]| ";

    if (c <= 0x20 || c == 0x7F)
        return 0;
    for (; *invalid; invalid++)
        if (c == *invalid)
            return 0;

    return 1;
}

/* Only 8.3 names can be created (no long file names yet) */
static int short_name_check(const char *name)
{
    size_t i, j;

    if (strlen(name) > 12)
        return -ENAMETOOLONG;
    if (!strcmp(name, ".") || !strcmp(name, ".."))
        return -EEXIST;
    for (i = 0; name[i] && name[i] != '.'; i++)
        if (i >= FILENAME_LEN || !short_name_char_valid(name[i]))
            return -EINVAL;
    if (i == 0)
        return -EINVAL;
    if (name[i] == '\0')
        return 0;
    for (j = 0, i++; name[i]; i++, j++)
        if (j >= FILE_EXT_LEN || !short_name_char_valid(name[i]))
            return -EINVAL;

    return j > 0 ? 0 : -EINVAL;
}

/* Splits an absolute path into its parent directory and last component */
static void path_split(const char *path, char *parent, char *name)
{
    const char *slash = strrchr(path, '/');
    size_t len = (size_t) (slash - path);

    if (len == 0) {
        strcpy(parent, "/");
    } else {
        memcpy(parent, path, len);
        parent[len] = '\0';
    }
    strncpy(name, slash + 1, NAME_MAX_8_3);
    name[NAME_MAX_8_3] = '\0';
}

static uint32_t entry_cluster(const entry_t *e)
{
    return WORDS_TO_LONG((uint32_t) e->high_cluster, (uint32_t) e->low_cluster);
}

static void root_entry(entry_t *e)
{
    memset(e, 0, sizeof(*e));
    memset(e->short_name, ' ', SHORT_NAME_LEN);
    e->short_name[0] = '/';
    e->attr = DIR_ATTR;
    e->low_cluster = rootfs->info.root_cluster & 0xFFFF;
    e->high_cluster = rootfs->info.root_cluster >> 16;
}

/* Finds the entry of an absolute path: 0, -ENOENT or -ENOTDIR */
static int vfat_lookup(const char *path, entry_t *out)
{
    char comp[NAME_MAX_8_3 + 1];
    entry_t cur, *found;
    dir_t *dir;

    if (rootfs == NULL)
        return -ENODEV;
    root_entry(&cur);
    path++;
    while (*path) {
        size_t len = 0;

        while (path[len] && path[len] != '/')
            len++;
        if (!(cur.attr & DIR_ATTR))
            return -ENOTDIR;
        if (len > NAME_MAX_8_3)
            return -ENOENT;
        memcpy(comp, path, len);
        comp[len] = '\0';

        dir = dir_init(rootfs, &cur);
        if (dir == NULL)
            return -ENOMEM;
        dir_scan(rootfs, dir);
        found = dir_search(dir, comp);
        dir_close(rootfs, dir);
        if (found == NULL)
            return -ENOENT;
        cur = *found;
        kfree(found);
        /* ".." of a directory in the root points to cluster 0 */
        if ((cur.attr & DIR_ATTR) && entry_cluster(&cur) == 0) {
            root_entry(&cur);
        }
        path += len;
        while (*path == '/')
            path++;
    }
    *out = cur;

    return 0;
}

static uint32_t fat_to_time(uint32_t stamp)
{
    struct rtc_civil c;
    uint16_t t = stamp & 0xFFFF, d = stamp >> 16;

    if (d == 0)
        return 0;
    c.year = 1980 + (d >> 9);
    c.month = (d >> 5) & 15;
    c.day = d & 31;
    c.hour = t >> 11;
    c.minute = (t >> 5) & 63;
    c.second = (t & 31) * 2;
    if (c.month < 1 || c.month > 12 || c.day < 1)
        return 0;

    return civil_to_time(&c);
}

static uint32_t time_to_fat(uint32_t now)
{
    struct rtc_civil c;
    uint16_t t, d;

    time_to_civil(now, &c);
    if (c.year < 1980)
        return 0;
    d = (uint16_t) (((c.year - 1980) << 9) | (c.month << 5) | c.day);
    t = (uint16_t) ((c.hour << 11) | (c.minute << 5) | (c.second / 2));

    return ((uint32_t) d << 16) | t;
}

static void entry_stat(const entry_t *e, struct stat *st)
{
    memset(st, 0, sizeof(*st));
    st->st_dev = 1;
    st->st_ino = entry_cluster(e);
    st->st_nlink = 1;
    st->st_blksize = (long) rootfs->volume->cluster_sizeb;
    if (e->attr & DIR_ATTR) {
        st->st_mode = S_IFDIR | 0755;
        st->st_nlink = 2;
    } else {
        st->st_mode = S_IFREG | ((e->attr & ATTR_READONLY) ? 0555 : 0755);
        st->st_size = (off_t) e->size;
    }
    st->st_blocks = (long) ((st->st_size + 511) / 512);
    st->st_mtime = (__b_time_t) fat_to_time(e->mtime);
    st->st_ctime = st->st_mtime;
    st->st_atime = st->st_mtime;
}

/* Writes data, size, timestamp and FAT of a modified file */
static int vfat_file_sync(struct vfat_file *vf)
{
    if (!vf->dirty)
        return 0;
    vf->ft->entry->mtime = time_to_fat(time_now());
    if (file_sync(rootfs, vf->ft))
        return -EIO;
    vf->dirty = 0;

    return 0;
}

static ssize_t vfat_read(struct file *f, void *buf, size_t n, off_t *pos)
{
    struct vfat_file *vf = f->priv;
    size_t r;

    if (*pos < 0)
        return -EINVAL;
    r = file_read_buf(vf->ft, rootfs, (uint32_t) *pos, buf, n);
    *pos += (off_t) r;

    return (ssize_t) r;
}

static ssize_t vfat_write(struct file *f, const void *buf, size_t n, off_t *pos)
{
    struct vfat_file *vf = f->priv;
    size_t w;

    if (f->flags & O_APPEND)
        *pos = (off_t) vf->ft->entry->size;
    if (*pos < 0)
        return -EINVAL;
    if (n == 0)
        return 0;
    w = file_write_buf(vf->ft, rootfs, (uint32_t) *pos, buf, n);
    if (w == 0)
        return -ENOSPC;
    vf->dirty = 1;
    *pos += (off_t) w;

    return (ssize_t) w;
}

static int vfat_fstat(struct file *f, struct stat *st)
{
    struct vfat_file *vf = f->priv;

    entry_stat(vf->ft->entry, st);
    if (vf->dirty)
        st->st_mtime = st->st_ctime = (__b_time_t) time_now();

    return 0;
}

static int vfat_ftruncate(struct file *f, off_t length)
{
    struct vfat_file *vf = f->priv;

    if (length < 0)
        return -EINVAL;
    if (file_truncate(vf->ft, rootfs, (uint32_t) length))
        return -ENOSPC;
    vf->dirty = 1;

    return 0;
}

static int vfat_fsync(struct file *f)
{
    return vfat_file_sync(f->priv);
}

static void vfat_close(struct file *f)
{
    struct vfat_file *vf = f->priv, **link;

    vfat_file_sync(vf);
    for (link = &open_files; *link != NULL; link = &(*link)->next) {
        if (*link == vf) {
            *link = vf->next;
            break;
        }
    }
    file_close(rootfs, vf->ft);
    kfree(vf);
}

static int vfat_poll(struct file *f, int events)
{
    (void) f;
    return events & (0x001 | 0x004);
}

static const struct file_ops vfat_file_ops = {
    .read = vfat_read,
    .write = vfat_write,
    .poll = vfat_poll,
    .stat = vfat_fstat,
    .truncate = vfat_ftruncate,
    .fsync = vfat_fsync,
    .close = vfat_close,
};

static void decode_83(const char *raw, uint8_t nt_flags, char *out)
{
    int i, j = 0;

    for (i = 0; i < FILENAME_LEN && raw[i] != ' '; i++) {
        char c = raw[i];
        /* Names are shown in lower case unless they come from a mixed-case LFN */
        (void) nt_flags;
        out[j++] = (c >= 'A' && c <= 'Z') ? (char) (c + 32) : c;
    }
    if (raw[FILENAME_LEN] != ' ') {
        out[j++] = '.';
        for (i = FILENAME_LEN; i < SHORT_NAME_LEN && raw[i] != ' '; i++) {
            char c = raw[i];
            out[j++] = (c >= 'A' && c <= 'Z') ? (char) (c + 32) : c;
        }
    }
    out[j] = '\0';
}

static int vfat_getdents(struct file *f, void *buf, size_t n)
{
    entry_t e;
    dir_t *dir;
    size_t used = 0;
    uint32_t index = (uint32_t) f->offset, visible;
    int at_end = 0;
    int err;

    err = vfat_lookup(f->path, &e);
    if (err)
        return err;
    dir = dir_init(rootfs, &e);
    if (dir == NULL)
        return -ENOMEM;
    dir_scan(rootfs, dir);

    for (;;) {
        char name[NAME_MAX_8_3 + 1];
        unsigned char type = DT_DIR;
        uint32_t ino = entry_cluster(&e);

        if (index == 0) {
            strcpy(name, ".");
        } else if (index == 1) {
            strcpy(name, "..");
        } else {
            entry_t *cur = NULL;
            size_t i;

            /* index counts ".", ".." and then the visible entries in directory order */
            for (i = 0, visible = 2; i < dir->num_entries && dir->entries[i] != NULL; i++) {
                entry_t *x = dir->entries[i];
                if (x->short_name[0] == '.' || (x->attr & ATTR_VOLUME))
                    continue;
                if (visible++ == index) {
                    cur = x;
                    break;
                }
            }
            if (cur == NULL) {
                at_end = 1;
                break;
            }
            decode_83(cur->short_name, (uint8_t) (cur->reserved & 0xFF), name);
            type = (cur->attr & DIR_ATTR) ? DT_DIR : DT_REG;
            ino = entry_cluster(cur);
        }
        if (dirent_emit(buf, n, &used, ino ? ino : 1, index + 1, type, name))
            break;
        index++;
    }
    dir_close(rootfs, dir);
    f->offset = (off_t) index;

    if (used == 0 && !at_end)
        return -EINVAL;

    return (int) used;
}

static int vfat_dir_stat(struct file *f, struct stat *st)
{
    return vfat_stat(f->path, st);
}

static const struct file_ops vfat_dir_ops = {
    .getdents = vfat_getdents,
    .stat = vfat_dir_stat,
};

int vfat_open(const char *path, int flags, mode_t mode, struct file **out)
{
    char parent[PATH_MAX], name[NAME_MAX_8_3 + 1];
    int acc = flags & O_ACCMODE;
    struct vfat_file *vf;
    struct file *f;
    entry_t e, pe;
    int created = 0;
    int err;

    (void) mode;
    if (strlen(path) >= PATH_MAX)
        return -ENAMETOOLONG;
    err = vfat_lookup(path, &e);
    if (err == -ENOENT && (flags & O_CREAT)) {
        path_split(path, parent, name);
        err = vfat_lookup(parent, &pe);
        if (err)
            return err;
        if (!(pe.attr & DIR_ATTR))
            return -ENOTDIR;
        err = short_name_check(strrchr(path, '/') + 1);
        if (err)
            return err;
        if (file_create(rootfs, parent, name))
            return -ENOSPC;
        created = 1;
        err = vfat_lookup(path, &e);
    }
    if (err)
        return err;
    if ((flags & O_CREAT) && (flags & O_EXCL) && !created)
        return -EEXIST;

    if (e.attr & DIR_ATTR) {
        if (acc != O_RDONLY)
            return -EISDIR;
        f = file_alloc(&vfat_dir_ops, flags, S_IFDIR | 0755, NULL, path);
        if (f == NULL)
            return -ENOMEM;
        *out = f;
        return 0;
    }
    if (flags & O_DIRECTORY)
        return -ENOTDIR;
    if (acc != O_RDONLY && (e.attr & ATTR_READONLY))
        return -EACCES;

    vf = kcalloc(1, sizeof(*vf));
    if (vf == NULL)
        return -ENOMEM;
    vf->ft = file_open(rootfs, &e);
    if (vf->ft == NULL) {
        kfree(vf);
        return -ENOMEM;
    }
    path_split(path, parent, name);
    vf->ft->path = strdup(parent);
    f = file_alloc(&vfat_file_ops, flags, S_IFREG | 0755, vf, path);
    if (vf->ft->path == NULL || f == NULL) {
        file_close(rootfs, vf->ft);
        kfree(vf);
        kfree(f);
        return -ENOMEM;
    }
    vf->next = open_files;
    open_files = vf;
    if ((flags & O_TRUNC) && acc != O_RDONLY && vf->ft->entry->size > 0) {
        file_truncate(vf->ft, rootfs, 0);
        vf->dirty = 1;
    }
    if (created)
        vf->dirty = 1;
    *out = f;

    return 0;
}

int vfat_stat(const char *path, struct stat *st)
{
    entry_t e;
    int err = vfat_lookup(path, &e);

    if (err)
        return err;
    entry_stat(&e, st);
    /* An open file may have unsynced changes */
    for (struct vfat_file *vf = open_files; vf != NULL; vf = vf->next) {
        if (entry_cluster(vf->ft->entry) == entry_cluster(&e)) {
            st->st_size = (off_t) vf->ft->entry->size;
            st->st_blocks = (long) ((st->st_size + 511) / 512);
            break;
        }
    }

    return 0;
}

static int vfat_is_open(const entry_t *e)
{
    for (struct vfat_file *vf = open_files; vf != NULL; vf = vf->next)
        if (entry_cluster(vf->ft->entry) == entry_cluster(e))
            return 1;

    return 0;
}

int vfat_unlink(const char *path)
{
    entry_t e;
    int err = vfat_lookup(path, &e);

    if (err)
        return err;
    if (e.attr & DIR_ATTR)
        return -EISDIR;
    if (vfat_is_open(&e))
        return -EBUSY;
    if (file_delete(rootfs, (char *) path))
        return -EIO;

    return 0;
}

int vfat_mkdir(const char *path)
{
    char parent[PATH_MAX], name[NAME_MAX_8_3 + 1];
    entry_t e;
    int err;

    if (strlen(path) >= PATH_MAX)
        return -ENAMETOOLONG;
    err = vfat_lookup(path, &e);
    if (err == 0)
        return -EEXIST;
    if (err != -ENOENT)
        return err;
    path_split(path, parent, name);
    err = vfat_lookup(parent, &e);
    if (err)
        return err;
    if (!(e.attr & DIR_ATTR))
        return -ENOTDIR;
    err = short_name_check(strrchr(path, '/') + 1);
    if (err)
        return err;
    if (dir_create(rootfs, parent, name))
        return -ENOSPC;

    return 0;
}

static int vfat_dir_empty(entry_t *e)
{
    dir_t *dir = dir_init(rootfs, e);
    int empty;

    if (dir == NULL)
        return -ENOMEM;
    dir_scan(rootfs, dir);
    empty = dir_is_empty(dir);
    dir_close(rootfs, dir);

    return empty;
}

int vfat_rmdir(const char *path)
{
    size_t len = strlen(path);
    entry_t e;
    int err;

    if (strcmp(path, "/") == 0)
        return -EBUSY;
    err = vfat_lookup(path, &e);
    if (err)
        return err;
    if (!(e.attr & DIR_ATTR))
        return -ENOTDIR;
    err = vfat_dir_empty(&e);
    if (err < 0)
        return err;
    if (!err)
        return -ENOTEMPTY;
    /* The working directory of a live process can't go away */
    for (struct process *p = proc_list; p != NULL; p = p->next_all)
        if (p->state != PROC_ZOMBIE && p->state != PROC_DEAD &&
            strncmp(p->cwd, path, len) == 0 && (p->cwd[len] == '\0' || p->cwd[len] == '/'))
            return -EBUSY;
    if (dir_delete(rootfs, (char *) path))
        return -EIO;

    return 0;
}

int vfat_truncate(const char *path, off_t length)
{
    struct file *f;
    int err;

    if (length < 0)
        return -EINVAL;
    err = vfat_open(path, O_WRONLY, 0, &f);
    if (err)
        return err;
    err = vfat_ftruncate(f, length);
    file_put(f);

    return err;
}

/* Overwrites the entry named short_name in the directory at path */
static int vfat_entry_override(const char *dir_path, const char *short_name, entry_t *with)
{
    dir_t *dir = dir_open_path(rootfs, (char *) dir_path);

    if (dir == NULL)
        return -EIO;
    dir_scan(rootfs, dir);
    dir_entry_override(rootfs, dir, (char *) short_name, with);
    dir_close(rootfs, dir);

    return 0;
}

int vfat_rename(const char *from, const char *to)
{
    char from_parent[PATH_MAX], to_parent[PATH_MAX], name[NAME_MAX_8_3 + 1];
    size_t from_len = strlen(from);
    entry_t e, t, moved, deleted;
    dir_t *dir;
    int err;

    if (strcmp(from, "/") == 0 || strcmp(to, "/") == 0)
        return -EBUSY;
    if (strncmp(to, from, from_len) == 0 && to[from_len] == '/')
        return -EINVAL;
    err = vfat_lookup(from, &e);
    if (err)
        return err;
    if (strcmp(from, to) == 0)
        return 0;
    if (!(e.attr & DIR_ATTR) && vfat_is_open(&e))
        return -EBUSY;

    err = vfat_lookup(to, &t);
    if (err == 0) {
        if ((t.attr & DIR_ATTR) && !(e.attr & DIR_ATTR))
            return -EISDIR;
        if (!(t.attr & DIR_ATTR) && (e.attr & DIR_ATTR))
            return -ENOTDIR;
        err = (t.attr & DIR_ATTR) ? vfat_rmdir(to) : vfat_unlink(to);
        if (err)
            return err;
    } else if (err != -ENOENT) {
        return err;
    }

    path_split(from, from_parent, name);
    path_split(to, to_parent, name);
    err = vfat_lookup(to_parent, &t);
    if (err)
        return err;
    if (!(t.attr & DIR_ATTR))
        return -ENOTDIR;
    err = short_name_check(strrchr(to, '/') + 1);
    if (err)
        return err;

    /* New entry pointing to the same clusters, then the old one is marked deleted */
    moved = e;
    entry_name_copy(&moved, name);
    moved.reserved = 0;
    dir = dir_open_path(rootfs, to_parent);
    if (dir == NULL)
        return -EIO;
    dir_scan(rootfs, dir);
    err = dir_entry_create(rootfs, dir, &moved) ? -ENOSPC : 0;
    dir_close(rootfs, dir);
    if (err)
        return err;

    memset(&deleted, 0, sizeof(deleted));
    deleted.short_name[0] = INVALID_ENTRY;
    err = vfat_entry_override(from_parent, e.short_name, &deleted);

    /* A directory moved elsewhere: its ".." follows */
    if (!err && (e.attr & DIR_ATTR) && strcmp(from_parent, to_parent) != 0) {
        entry_t dotdot;
        uint32_t parent_cluster = entry_cluster(&t);

        memset(&dotdot, 0, sizeof(dotdot));
        memset(dotdot.short_name, ' ', SHORT_NAME_LEN);
        dotdot.short_name[0] = dotdot.short_name[1] = '.';
        dotdot.attr = DIR_ATTR;
        if (parent_cluster == rootfs->info.root_cluster)
            parent_cluster = 0;
        dotdot.low_cluster = parent_cluster & 0xFFFF;
        dotdot.high_cluster = parent_cluster >> 16;
        err = vfat_entry_override(to, "..         ", &dotdot);
    }
    fat_fs_sync(rootfs);

    return err;
}

void vfat_sync(void)
{
    if (rootfs == NULL)
        return;
    for (struct vfat_file *vf = open_files; vf != NULL; vf = vf->next) {
        cache_flush(vf->ft->cache, rootfs);
        vfat_file_sync(vf);
    }
    fat_fs_sync(rootfs);
}
