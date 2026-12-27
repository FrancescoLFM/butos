#ifndef FS_INOTIFY_H
#define FS_INOTIFY_H

#include <fs/vfs.h>
#include <butos/inotify.h>

/*
 * inotify: an open file from which a program reads what happens to the files
 * and directories it watches. A watch holds a reference to its vnode, which has
 * the list of its watches; vfs.c reports the events with the functions below.
 *
 * vnodes don't know their name, so who watches a directory hears about its files
 * through the name they were opened with, if it still is an entry of the directory.
 */

struct inotify_watch;

/* The descriptor of a new instance, flags: IN_NONBLOCK, IN_CLOEXEC */
int inotify_create(int flags);
/* The watch number, or -errno. The caller has checked the permissions */
int inotify_watch_vnode(struct file *f, struct vnode *vp, uint32_t mask);
int inotify_unwatch(struct file *f, int wd);

/* Something happened to an entry of dir; cookie: see struct inotify_event */
void inotify_entry(struct vnode *dir, uint32_t event, const char *name, int isdir, uint32_t cookie);
uint32_t inotify_cookie(void);
/* Something happened to vp, found through path: also who watches its directory hears of it */
void inotify_vnode(struct vnode *vp, uint32_t event, const char *path);
/* The same through an open file */
void inotify_file(struct file *f, uint32_t event);
/* A name of vp was removed. If it was the last one its watches end */
void inotify_unlinked(struct vnode *vp);

/* References that watches hold to vp */
int inotify_refs(struct vnode *vp);
/* The filesystem is about to go: ends its watches */
void inotify_unmount(struct mount *m);

#endif
