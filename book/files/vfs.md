# The virtual file system

`cat` can print a file of the disk, one of a partition with another format, `/proc/meminfo`, which isn't stored anywhere, or `/dev/tty`, which is a keyboard. It is the same program in all cases. The layer that makes them look alike is the *virtual file system*, VFS.

<Diagram name="files" />

## Vnodes

Every file in use is represented in memory by a `struct vnode`: type, permissions, owner, and a pointer to a table of functions.

```c [src/fs/vfs.h]
struct vnode_ops {
    /* dir: find name (never "." or "..", except ".." on a non-root directory),
       *out gets a new reference */
    int (*lookup)(struct vnode *dir, const char *name, struct vnode **out);
    int (*create)(struct vnode *dir, const char *name, mode_t mode, struct vnode **out);
...
    ssize_t (*read)(struct vnode *vp, struct file *f, void *buf, size_t n, off_t off);
    ssize_t (*write)(struct vnode *vp, struct file *f, const void *buf, size_t n, off_t off);
```

It is what other languages call an interface, made by hand in C. Each file system fills the table with its own functions, and the rest of the kernel calls `vp->ops->read` without knowing who will answer.

There is at most one vnode for each file, however many programs have it open. Everyone sees the same size and the same permissions, and they are updated in one place.

## From a path to a vnode

`namei` ("name to inode", the name it has had since the 1970s) walks the path one component at a time:

1. Start from the root if the path begins with `/`, otherwise from the working directory.
2. Take the next name. Is this a directory? May the user go through it?
3. Ask the file system to `lookup` the name.
4. If the result is a symbolic link, put its text in place of the name and go on from there.
5. If another file system is mounted on it, move to the root of that one.
6. Repeat until the end.

Each step has its traps. Links can form a circle, so after 16 the answer is `ELOOP`. And there is one in step 4 that has nothing to do with paths:

```c [src/fs/namei.c]
            /* In a directory like /tmp, a link of somebody else is likely a trap */
            if ((dir->mode & (S_ISVTX | S_IWOTH)) == (S_ISVTX | S_IWOTH) &&
                vp->uid != current->cred.euid && vp->uid != dir->uid) {
                err = -EACCES;
                break;
            }
```

In `/tmp` anybody can write. A user could put there a link called like the temporary file of some program of root, and pointing to `/etc/passwd`: root would overwrite it without noticing. Refusing to follow such links stops the whole family of tricks.

## Three levels

What is a file descriptor, then? There are three things, one after the other:

- the **descriptor**, a small number, an index in a table of the process;
- the **open file**, `struct file`: the current position, the flags given to `open`;
- the **vnode**, the file.

The middle level explains some odd facts of Unix. After `fork`, parent and child have different tables that point to the *same* open files, so they share the position: this is why two commands in `(echo a; echo b) > f` don't overwrite each other. Two separate `open` of the same file have separate positions.

Not everything open is a file with a name. Pipes and sockets are a `struct file` with their own functions and no vnode at all.

## Permissions in one place

Owner, group, others; read, write, execute. The rules are checked by the VFS, never by the file systems, which trust who calls them. A new file system can't get them wrong.

Deleting a file surprises many people: it requires permission to write in the *directory*, not on the file. You are changing the list of names. In `/tmp`, where everybody can write, the "sticky" bit adds that only the owner can remove a file.

## Files without a name

`unlink` removes the name. If a program has the file open, the vnode stays, with its data, until the last one closes it. So a program can create a temporary file, delete it at once and go on using it: whatever happens, it won't be left behind.

## Try it

```sh
mount
(echo a; echo b) > /tmp/f; cat /tmp/f
exec 3< /tmp/f; rm /tmp/f; ls -l /proc/$$/fd; cat <&3; exec 3<&-
ln -s /tmp/l2 /tmp/l1; ln -s /tmp/l1 /tmp/l2; cat /tmp/l1
```

The third line reads a file that has no name anymore.

## Sources

`src/fs/vfs.c`, `src/fs/vfs.h`, `src/fs/namei.c`, `src/fs/file.c`
