#ifndef FS_PIPE_H
#define FS_PIPE_H

#include <fs/file.h>

/* Bytes a pipe holds; writes up to PIPE_BUF bytes are atomic */
#define PIPE_SIZE   (64 * 1024)
#define PIPE_BUF    4096

/* Creates a pipe: out[0] is the read end, out[1] the write end (flags: O_NONBLOCK) */
int pipe_create(struct file *out[2], int flags);

#endif
