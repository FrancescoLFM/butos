#ifndef _LIBC_STDIO_IMPL_H
#define _LIBC_STDIO_IMPL_H

#include <stdio.h>
#include <sys/types.h>
#include "../internal/lock.h"

#define UNGET   8   /* bytes reserved before the buffer for ungetc */

#define F_NORD  0x0001  /* not readable */
#define F_NOWR  0x0002  /* not writable */
#define F_EOF   0x0004
#define F_ERR   0x0008
#define F_APP   0x0010  /* append mode */
#define F_SVB   0x0020  /* buffering mode decided (setvbuf or first use) */
#define F_MYBUF 0x0040  /* buffer allocated by the libc */
#define F_STATIC 0x0080 /* stdin/stdout/stderr: the FILE itself is not freed */
#define F_UNBUF 0x0100  /* unbuffered */
#define F_NOSEEK 0x0200 /* lseek failed once: pipe or tty */
#define F_POS   0x0400  /* pos is the offset of fd */
#define F_WINDOW 0x0800 /* the read buffer holds what precedes pos in the file: fseek may stay in it */

struct __butos_file {
    unsigned flags;
    unsigned char *rpos, *rend;             /* read window inside buf */
    unsigned char *wbase, *wpos, *wend;     /* write window inside buf */
    unsigned char *buf;                     /* UNGET bytes before it are usable */
    size_t bufsize;
    int fd;
    off_t pos;                              /* see F_POS */
    int lbf;                                /* '\n' if line buffered, -1 otherwise */
    size_t (*read)(FILE *, unsigned char *, size_t);
    size_t (*write)(FILE *, const unsigned char *, size_t);
    off_t (*seek)(FILE *, off_t, int);
    int (*close)(FILE *);
    void *cookie;
    pid_t pid;                              /* popen child */
    char *tmpname;                          /* file to remove on fclose */
    FILE *prev, *next;                      /* list of open streams */
    unsigned char ubuf[UNGET + 1];          /* read buffer of unbuffered streams */
    volatile int lock;                      /* see __lock */
    void *volatile owner;                   /* thread that has the lock */
    int depth;                              /* times it took it */
};

extern FILE *__stdio_head;

/*
 * Public functions lock the stream, the ones that start with "__" want it
 * locked. Order: stream, then __stdio_list_lock, then the lock of malloc
 * (fflush(NULL) goes against it, only for the streams with pending output).
 */
#ifdef BUTOS_HOSTTEST
#define FLOCK(f)    ((void) (f))
#define FUNLOCK(f)  ((void) (f))
#else
#define FLOCK(f)    do { if (__libc_threaded) flockfile(f); } while (0)
#define FUNLOCK(f)  do { if (__libc_threaded) funlockfile(f); } while (0)
#endif

/* default operations on f->fd */
size_t __stdio_read(FILE *, unsigned char *, size_t);
size_t __stdio_write(FILE *, const unsigned char *, size_t);
off_t __stdio_seek(FILE *, off_t, int);
int __stdio_close(FILE *);

int __towrite(FILE *);
int __toread(FILE *);
int __uflow(FILE *);
size_t __fwritex(const unsigned char *, size_t, FILE *);
int __fflush_one(FILE *);
int __fmodeflags(const char *);
FILE *__fdopen_flags(int fd, int oflags);
void __file_link(FILE *);
void __file_unlink(FILE *);

/* buffer used for reading: unbuffered streams read one byte at a time */
#define RBUF(f)     (((f)->flags & F_UNBUF) || !(f)->buf ? (f)->ubuf + UNGET : (f)->buf)
#define RBUFSIZE(f) (((f)->flags & F_UNBUF) || !(f)->buf ? (size_t) 1 : (f)->bufsize)

#define getc_fast(f) ((f)->rpos != (f)->rend ? *(f)->rpos++ : __uflow(f))

#endif
