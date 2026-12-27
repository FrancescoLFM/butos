#ifndef FS_VFS_H
#define FS_VFS_H

#include <fs/file.h>
#include <fs/path.h>
#include <butos/stat.h>

/*
 * Virtual file system.
 *
 * A vnode is the in-memory handle of a file of a mounted filesystem. There
 * is at most one vnode per (mount, inode number): they are kept in a hash
 * table and refcounted (open files, working directories, mount points and
 * path walks hold references). When the last reference goes away the
 * filesystem's inactive op runs, which also frees the storage of a file
 * that was unlinked while it was still open.
 *
 * Mounts: "/" (the first ext2 or FAT32 partition), "/dev" (devfs), "/proc" (procfs),
 * "/tmp" (tmpfs), plus whatever mount(2) adds. A mounted-on directory
 * points to the mount covering it; path walks (namei.c) cross mount points
 * in both directions.
 *
 * Filesystem ops never sleep (single CPU, the kernel is not preemptible),
 * so they need no locking. They return 0 / a count or -errno.
 */

struct vnode;
struct mount;
struct process;
struct statvfs;

/* Directory listing callback, next is the position after the entry: nonzero when the
   caller's buffer is full (the entry is not consumed and the position stays before it) */
typedef int (*filldir_t)(void *ctx, const char *name, uint32_t ino, unsigned char type, off_t next);

/* struct vattr mask bits */
#define VA_MODE     1
#define VA_ATIME    2
#define VA_MTIME    4
#define VA_OWNER    8
#define VA_NOW      16      /* the times are the current one: writing permission is enough */

struct vattr {
    int mask;
    mode_t mode;            /* permission bits only */
    uint32_t atime, mtime;
    uid_t uid;              /* ID_NONE: unchanged (only as an argument of vfs_*setattr) */
    gid_t gid;
};

/* The ops trust their caller about permissions: vfs.c and namei.c check them. New files
   get the owner and mode that vfs_new_attr says */
struct vnode_ops {
    /* dir: find name (never "." or "..", except ".." on a non-root directory),
       *out gets a new reference */
    int (*lookup)(struct vnode *dir, const char *name, struct vnode **out);
    int (*create)(struct vnode *dir, const char *name, mode_t mode, struct vnode **out);
    int (*mkdir)(struct vnode *dir, const char *name, mode_t mode);
    /* New AF_UNIX socket file, *out gets a new reference */
    int (*mksock)(struct vnode *dir, const char *name, mode_t mode, struct vnode **out);
    /* vp is the vnode of name, already looked up by the caller */
    int (*unlink)(struct vnode *dir, const char *name, struct vnode *vp);
    int (*rmdir)(struct vnode *dir, const char *name, struct vnode *vp);
    /* Moves vp from odir/oname to ndir/nname; target is the vnode already at
       ndir/nname (NULL if none) and has been checked to be compatible */
    int (*rename)(struct vnode *odir, const char *oname, struct vnode *vp,
                  struct vnode *ndir, const char *nname, struct vnode *target);
    int (*link)(struct vnode *dir, const char *name, struct vnode *vp);
    int (*symlink)(struct vnode *dir, const char *name, const char *target);
    /* Returns the length of the link text copied into buf (not terminated) */
    int (*readlink)(struct vnode *vp, char *buf, size_t size);
    /* Magic links (/proc/<pid>/fd/<n>): the object the link stands for, either a
       vnode (*out) or, for objects without one like pipes, an open file (*fout) */
    int (*follow)(struct vnode *vp, struct vnode **out, struct file **fout);
    /* f may be NULL (kernel reads) */
    ssize_t (*read)(struct vnode *vp, struct file *f, void *buf, size_t n, off_t off);
    ssize_t (*write)(struct vnode *vp, struct file *f, const void *buf, size_t n, off_t off);
    int (*truncate)(struct vnode *vp, off_t length);
    /* For mmap: frame of a page, which stays in the file until truncate (-EFAULT past the end) */
    int (*getpage)(struct vnode *vp, uint32_t index, uintptr_t *frame);
    /* Without getpage: files can be mapped, through pages that mm/vmobj.c reads and writes */
    int cache_pages;
    /* Lists entries from *pos (opaque cookie >= 2, advanced past every entry
       consumed), without "." and ".."; returns 0 or -errno */
    int (*readdir)(struct vnode *dir, off_t *pos, filldir_t fill, void *ctx);
    /* Fills everything but st_dev */
    int (*getattr)(struct vnode *vp, struct stat *st);
    /* The mode and the owner given are final, both ids valid */
    int (*setattr)(struct vnode *vp, const struct vattr *va);
    /* Replaces the check of vfs_permission */
    int (*permission)(struct vnode *vp, int mask);
    /* A new open file description: devices replace f->ops/f->priv here */
    int (*open)(struct vnode *vp, struct file *f);
    /* Last reference to an open file description of vp dropped */
    void (*close)(struct vnode *vp, struct file *f);
    int (*fsync)(struct vnode *vp);
    /* Last reference to the vnode dropped: free the private data (and the
       storage if the file was unlinked) */
    void (*inactive)(struct vnode *vp);
};

struct vnode {
    int refcount;
    struct mount *mnt;
    uint32_t ino;
    mode_t mode;                /* type and permission bits, kept current by the fs */
    uid_t uid;                  /* owner, likewise */
    gid_t gid;
    uint32_t rdev;              /* devices: major << 8 | minor */
    int unlinked;               /* no name left: not in the hash table anymore */
    const struct vnode_ops *ops;
    void *priv;
    struct vmobj *obj;          /* while the file is mapped (mm/vmobj.h) */
    struct inotify_watch *watches;  /* who wants to know what happens to it (inotify.h) */
    struct mount *mounted;      /* mount covering this directory, if any */
    struct vnode *hash_next;
    struct vnode *all_next, *all_prev;
};

struct fs_ops {
    int (*statvfs)(struct mount *m, struct statvfs *st);
    /* Writes cached changes back */
    int (*sync)(struct mount *m);
    /* The machine is about to stop: like sync, and nothing will be written anymore */
    void (*shutdown)(struct mount *m);
    /* The mount is going away, every vnode but the root one is gone */
    void (*unmount)(struct mount *m);
};

struct fs_type {
    const char *name;
    /* Fills m->root, m->ops, m->priv; source is the device path or "none" */
    int (*mount)(struct mount *m, const char *source, const void *data);
};

struct mount {
    struct mount *next;
    const struct fs_type *type;
    const struct fs_ops *ops;
    struct vnode *root;         /* referenced */
    struct vnode *covered;      /* referenced, NULL for "/" */
    int flags;                  /* MS_RDONLY, MS_NOSUID */
    uint32_t dev;               /* st_dev of its files */
    char source[32];
    void *priv;
};

extern struct mount *mount_list;

/* Filesystem types (ext2.c, fat32.c, tmpfs.c, procfs.c, devfs.c) */
extern const struct fs_type ext2_fs_type;
extern const struct fs_type fat32_fs_type;
extern const struct fs_type tmpfs_fs_type;
extern const struct fs_type procfs_fs_type;
extern const struct fs_type devfs_fs_type;

/* Vnode cache */
/* Cached vnode of (m, ino) with a new reference, NULL if not in memory */
struct vnode *vnode_find(struct mount *m, uint32_t ino);
/* New vnode with one reference, hashed under (m, ino) */
struct vnode *vnode_new(struct mount *m, uint32_t ino, mode_t mode, const struct vnode_ops *ops, void *priv);
struct vnode *vnode_get(struct vnode *vp);
void vnode_put(struct vnode *vp);
/* The file got another inode number (renamed FAT files) */
void vnode_rehash(struct vnode *vp, uint32_t ino);
/* The file lost its last name: it lives until the last reference goes */
void vnode_unhash(struct vnode *vp);

/* Mounts root, /dev, /proc, /tmp, /run (creating missing mount points) */
int vfs_init(void);

/*
 * Path based operations for the running process: paths are absolute or
 * relative to its working directory.
 */
int vfs_open(const char *path, int flags, mode_t mode, struct file **out);
/* Opens a program: it must be executable, not readable */
int vfs_open_exec(const char *path, struct file **out);
/* Opens a vnode as a new open file description (takes no reference of vp) */
int vfs_open_vnode(struct vnode *vp, int flags, const char *path, struct file **out);
int vfs_stat(const char *path, struct stat *st, int follow);
/* access(2): with the real ids instead of the effective ones */
int vfs_access(const char *path, int mode);
int vfs_unlink(const char *path);
int vfs_mkdir(const char *path, mode_t mode);
int vfs_rmdir(const char *path);
int vfs_rename(const char *from, const char *to);
int vfs_truncate(const char *path, off_t length);
int vfs_link(const char *from, const char *to);
int vfs_symlink(const char *target, const char *path);
int vfs_readlink(const char *path, char *buf, size_t size);
/* inotify_add_watch on an instance */
int vfs_watch(struct file *instance, const char *path, uint32_t mask);
int vfs_setattr(const char *path, const struct vattr *va, int follow);
int vfs_chdir(const char *path);
/* AF_UNIX names: creates a socket file (-EEXIST if the path exists), finds an existing one
   (-ECONNREFUSED if it isn't a socket); *out gets a new reference */
int vfs_create_socket(const char *path, mode_t mode, struct vnode **out);
int vfs_lookup_socket(const char *path, struct vnode **out);
int vfs_fchdir(struct file *f);
/* Absolute path of the working directory into buf: its length with the NUL */
int vfs_getcwd(char *buf, size_t size);
int vfs_statvfs(const char *path, struct statvfs *st);
int vfs_mount(const char *source, const char *target, const char *fstype, int flags, const void *data);
int vfs_umount(const char *target);
/* Writes every cached change of every filesystem back */
void vfs_sync(void);
/* The same before the machine stops */
void vfs_shutdown(void);

/* Open file ops of vnodes (regular files, directories); devices replace them
   in their open hook and can reuse vnode_file_stat */
extern const struct file_ops vnode_file_ops;
int vnode_file_stat(struct file *f, struct stat *st);

/* Permissions of the running process on vp, mask of R_OK, W_OK, X_OK: 0 or -EACCES */
int vfs_permission(struct vnode *vp, int mask);
/* Owner and permission bits of something new in dir with the bits asked for in mode */
void vfs_new_attr(struct vnode *dir, mode_t mode, struct vattr *va);

/* Vnode helpers */
int vfs_getattr(struct vnode *vp, struct stat *st);
int vfs_fsetattr(struct vnode *vp, const struct vattr *va);
int vfs_vstatvfs(struct vnode *vp, struct statvfs *st);
/* Absolute path of a directory vnode (walking ".." up to the root): its length
   with the NUL, or -errno */
int vfs_path_of(struct vnode *vp, char *buf, size_t size);
/* Working directory of p (the root when it has none yet), new reference */
struct vnode *vfs_cwd(struct process *p);
struct vnode *vfs_root(void);

/* Process hooks: fork inherits the working directory, exit drops it */
void vfs_proc_fork(struct process *child, struct process *parent);
void vfs_proc_exit(struct process *p);

/* Fills a struct butos_dirent at buf + *used if it fits in size: 0, or -1 when full */
int dirent_emit(void *buf, size_t size, size_t *used, uint32_t ino, uint32_t off,
                unsigned char type, const char *name);

/* d_type of a mode */
unsigned char mode_to_dtype(mode_t mode);

#endif
