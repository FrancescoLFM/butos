#ifndef _BUTOS_INOTIFY_H
#define _BUTOS_INOTIFY_H

/* Notification of what happens to files, same values as Linux */

struct inotify_event {
    int wd;                     /* watch, -1 for IN_Q_OVERFLOW */
    unsigned int mask;
    unsigned int cookie;        /* the same for the two halves of a rename */
    unsigned int len;           /* bytes of name, padding included */
    char name[];                /* entry of the watched directory, NUL terminated */
};

#define IN_ACCESS           0x00000001
#define IN_MODIFY           0x00000002
#define IN_ATTRIB           0x00000004
#define IN_CLOSE_WRITE      0x00000008
#define IN_CLOSE_NOWRITE    0x00000010
#define IN_OPEN             0x00000020
#define IN_MOVED_FROM       0x00000040
#define IN_MOVED_TO         0x00000080
#define IN_CREATE           0x00000100
#define IN_DELETE           0x00000200
#define IN_DELETE_SELF      0x00000400
#define IN_MOVE_SELF        0x00000800
#define IN_CLOSE            (IN_CLOSE_WRITE | IN_CLOSE_NOWRITE)
#define IN_MOVE             (IN_MOVED_FROM | IN_MOVED_TO)
#define IN_ALL_EVENTS       0x00000FFF

/* Only in events */
#define IN_UNMOUNT          0x00002000
#define IN_Q_OVERFLOW       0x00004000      /* some events were lost */
#define IN_IGNORED          0x00008000      /* the watch is gone */
#define IN_ISDIR            0x40000000

/* Only for inotify_add_watch */
#define IN_ONLYDIR          0x01000000
#define IN_DONT_FOLLOW      0x02000000
#define IN_EXCL_UNLINK      0x04000000      /* ignored */
#define IN_MASK_CREATE      0x10000000      /* -EEXIST if there is one */
#define IN_MASK_ADD         0x20000000
#define IN_ONESHOT          0x80000000

/* Flags of inotify_init1: O_NONBLOCK and O_CLOEXEC */
#define IN_NONBLOCK         04000
#define IN_CLOEXEC          02000000

#endif
