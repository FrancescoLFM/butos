#ifndef NET_FDLIST_H
#define NET_FDLIST_H

#include <fs/file.h>

/* Open files travelling in a message (SCM_RIGHTS), each with its own reference */

#define FDLIST_MAX  OPEN_MAX    /* in one message */

struct fdlist {
    struct fdlist *next;
    uint32_t pos;               /* queued on a stream: offset of the first byte it came with... */
    size_t len;                 /* ...and how many bytes were sent together */
    int n;
    struct file *files[FDLIST_MAX];
};

/* Drops the files and the list (may be NULL) */
void fdlist_free(struct fdlist *l);

#endif
