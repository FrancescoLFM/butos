/* stdio core: stream objects, buffering, open/close/flush */

#include <stdio.h>
#include <stdio_ext.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include "stdio_impl.h"
#include "../internal/libc.h"
#ifndef BUTOS_HOSTTEST
#include "../internal/pthread_impl.h"
#endif

static unsigned char stdin_buf[UNGET + BUFSIZ];
static unsigned char stdout_buf[UNGET + BUFSIZ];

static FILE f_stderr;
static FILE f_stdout;

static FILE f_stdin = {
    .flags = F_NOWR | F_STATIC, .buf = stdin_buf + UNGET, .bufsize = BUFSIZ, .fd = 0, .lbf = -1,
    .read = __stdio_read, .write = __stdio_write, .seek = __stdio_seek, .close = __stdio_close,
    .next = &f_stdout,
};
static FILE f_stdout = {
    .flags = F_NORD | F_STATIC, .buf = stdout_buf + UNGET, .bufsize = BUFSIZ, .fd = 1, .lbf = -1,
    .read = __stdio_read, .write = __stdio_write, .seek = __stdio_seek, .close = __stdio_close,
    .prev = &f_stdin, .next = &f_stderr,
};
static FILE f_stderr = {
    .flags = F_NORD | F_STATIC | F_UNBUF | F_SVB, .buf = NULL, .bufsize = 0, .fd = 2, .lbf = -1,
    .read = __stdio_read, .write = __stdio_write, .seek = __stdio_seek, .close = __stdio_close,
    .prev = &f_stdout,
};

FILE *stdin = &f_stdin;
FILE *stdout = &f_stdout;
FILE *stderr = &f_stderr;
FILE *__stdio_head = &f_stdin;
volatile int __stdio_list_lock;

size_t __stdio_read(FILE *f, unsigned char *buf, size_t n)
{
    ssize_t r;

    f->flags &= ~F_WINDOW;
    do
        r = read(f->fd, buf, n);
    while (r < 0 && errno == EINTR);
    if (r <= 0) {
        f->flags |= r ? F_ERR : F_EOF;
        return 0;
    }
    f->pos += r;
    return (size_t) r;
}

size_t __stdio_write(FILE *f, const unsigned char *buf, size_t n)
{
    size_t done = 0;

    f->flags &= ~(F_POS | F_WINDOW);
    while (done < n) {
        ssize_t r = write(f->fd, buf + done, n - done);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            f->flags |= F_ERR;
            break;
        }
        if (r == 0) {
            f->flags |= F_ERR;
            break;
        }
        done += (size_t) r;
    }
    return done;
}

off_t __stdio_seek(FILE *f, off_t off, int whence)
{
    off_t r = lseek(f->fd, off, whence);
    f->flags &= ~(F_POS | F_WINDOW);
    if (r >= 0) {
        f->pos = r;
        f->flags |= F_POS;
    } else if (errno == ESPIPE) {
        f->flags |= F_NOSEEK;
    }
    return r;
}

int __stdio_close(FILE *f)
{
    return close(f->fd);
}

void __file_link(FILE *f)
{
    LOCK(&__stdio_list_lock);
    f->prev = NULL;
    f->next = __stdio_head;
    if (__stdio_head)
        __stdio_head->prev = f;
    __stdio_head = f;
    UNLOCK(&__stdio_list_lock);
}

void __file_unlink(FILE *f)
{
    LOCK(&__stdio_list_lock);
    if (f->prev)
        f->prev->next = f->next;
    else if (__stdio_head == f)
        __stdio_head = f->next;
    if (f->next)
        f->next->prev = f->prev;
    f->prev = f->next = NULL;
    UNLOCK(&__stdio_list_lock);
}

/* Decides the buffering of a stream on first use */
static void setup_buffer(FILE *f)
{
    if (!(f->flags & F_SVB)) {
        f->flags |= F_SVB;
        if (f->fd >= 0 && f->write == __stdio_write && isatty(f->fd))
            f->lbf = '\n';
    }
    if (!f->buf && !(f->flags & F_UNBUF)) {
        unsigned char *b = malloc(UNGET + BUFSIZ);
        if (b) {
            f->buf = b + UNGET;
            f->bufsize = BUFSIZ;
            f->flags |= F_MYBUF;
        } else {
            f->flags |= F_UNBUF;
        }
    }
}

int __towrite(FILE *f)
{
    if (f->flags & F_NOWR) {
        f->flags |= F_ERR;
        errno = EBADF;
        return EOF;
    }
    if (f->rpos) {
        /* switching from reading: give back what was read ahead */
        if (f->rpos != f->rend && !(f->flags & F_NOSEEK))
            f->seek(f, -(off_t) (f->rend - f->rpos), SEEK_CUR);
        f->rpos = f->rend = NULL;
    }
    setup_buffer(f);
    if ((f->flags & F_UNBUF) || !f->buf) {
        /* zero sized window: every write goes straight to f->write */
        f->wbase = f->wpos = f->wend = f->ubuf;
    } else {
        f->wbase = f->wpos = f->buf;
        f->wend = f->buf + f->bufsize;
    }
    return 0;
}

int __toread(FILE *f)
{
    if (f->flags & F_NORD) {
        f->flags |= F_ERR;
        errno = EBADF;
        return EOF;
    }
    if (f->wend) {
        if (f->wpos != f->wbase && __fflush_one(f))
            return EOF;
        f->wbase = f->wpos = f->wend = NULL;
    }
    if (!f->rpos) {
        setup_buffer(f);
        f->rpos = f->rend = RBUF(f);
    }
    return 0;
}

int __uflow(FILE *f)
{
    unsigned char *b;
    size_t n, size;

    if (__toread(f))
        return EOF;
    if (f->rpos != f->rend)
        return *f->rpos++;
    /* interactive input: show pending prompts first */
    if (f == stdin || f->lbf >= 0)
        fflush(stdout);
    if (f->flags & F_EOF)
        return EOF;
    b = RBUF(f);
    size = RBUFSIZE(f);
    n = f->read(f, b, size);
    if (!n) {
        f->rpos = f->rend = b;
        return EOF;
    }
    f->rpos = b;
    f->rend = b + n;
    if (f->flags & F_POS)
        f->flags |= F_WINDOW;
    return *f->rpos++;
}

size_t __fwritex(const unsigned char *s, size_t n, FILE *f)
{
    size_t done = 0;

    if (!f->wend && __towrite(f))
        return 0;
    if (f->lbf >= 0) {
        size_t i;
        for (i = n; i && s[i - 1] != (unsigned char) f->lbf; i--)
            ;
        if (i) {
            /* everything up to the last newline goes out now */
            if (i <= (size_t) (f->wend - f->wpos)) {
                memcpy(f->wpos, s, i);
                f->wpos += i;
                if (__fflush_one(f))
                    return 0;
            } else {
                if (__fflush_one(f))
                    return 0;
                if (f->write(f, s, i) < i)
                    return 0;
            }
            s += i;
            n -= i;
            done = i;
        }
    }
    if (n > (size_t) (f->wend - f->wpos)) {
        if (f->wpos != f->wbase && __fflush_one(f))
            return done;
        if (n >= f->bufsize)
            return done + f->write(f, s, n);
    }
    memcpy(f->wpos, s, n);
    f->wpos += n;
    return done + n;
}

int __fflush_one(FILE *f)
{
    if (f->wend && f->wpos != f->wbase) {
        size_t len = (size_t) (f->wpos - f->wbase);
        size_t w = f->write(f, f->wbase, len);
        if (w < len) {
            /* keep what could not be written */
            memmove(f->wbase, f->wbase + w, len - w);
            f->wpos = f->wbase + (len - w);
            f->flags |= F_ERR;
            return EOF;
        }
        f->wpos = f->wbase;
    }
    if (f->rpos && f->rpos != f->rend && !(f->flags & F_NOSEEK) && f->seek) {
        if (f->seek(f, -(off_t) (f->rend - f->rpos), SEEK_CUR) >= 0)
            f->rpos = f->rend = NULL;
    }
    /* From now on others may move the descriptor */
    f->flags &= ~(F_POS | F_WINDOW);
    return 0;
}

/* Streams without pending output are left alone: a thread may be blocked reading one, with its lock */
static int flush_all(void)
{
    int r = 0;

    LOCK(&__stdio_list_lock);
    for (FILE *f = __stdio_head; f; f = f->next) {
        if (!f->wend || f->wpos == f->wbase)
            continue;
        FLOCK(f);
        if (f->wend && f->wpos != f->wbase && __fflush_one(f))
            r = EOF;
        FUNLOCK(f);
    }
    UNLOCK(&__stdio_list_lock);
    return r;
}

int fflush(FILE *f)
{
    int r;

    if (!f)
        return flush_all();
    FLOCK(f);
    r = __fflush_one(f);
    FUNLOCK(f);
    return r;
}

void __stdio_exit(void)
{
    flush_all();
}

int __fmodeflags(const char *mode)
{
    int flags;

    if (strchr(mode, '+'))
        flags = O_RDWR;
    else if (*mode == 'r')
        flags = O_RDONLY;
    else
        flags = O_WRONLY;
    if (strchr(mode, 'x'))
        flags |= O_EXCL;
    if (strchr(mode, 'e'))
        flags |= O_CLOEXEC;
    if (*mode != 'r')
        flags |= O_CREAT;
    if (*mode == 'w')
        flags |= O_TRUNC;
    if (*mode == 'a')
        flags |= O_APPEND;
    return flags;
}

FILE *__fdopen_flags(int fd, int oflags)
{
    FILE *f = calloc(1, sizeof *f);

    if (!f)
        return NULL;
    f->fd = fd;
    f->lbf = -1;
    if ((oflags & O_ACCMODE) == O_RDONLY)
        f->flags |= F_NOWR;
    else if ((oflags & O_ACCMODE) == O_WRONLY)
        f->flags |= F_NORD;
    if (oflags & O_APPEND)
        f->flags |= F_APP;
    f->read = __stdio_read;
    f->write = __stdio_write;
    f->seek = __stdio_seek;
    f->close = __stdio_close;
    __file_link(f);
    return f;
}

FILE *fopen(const char *path, const char *mode)
{
    int flags, fd;
    FILE *f;

    if (!strchr("rwa", *mode)) {
        errno = EINVAL;
        return NULL;
    }
    flags = __fmodeflags(mode);
    fd = open(path, flags, 0666);
    if (fd < 0)
        return NULL;
    f = __fdopen_flags(fd, flags);
    if (!f)
        close(fd);
    return f;
}

FILE *fdopen(int fd, const char *mode)
{
    int flags;

    if (!strchr("rwa", *mode)) {
        errno = EINVAL;
        return NULL;
    }
    if (fcntl(fd, F_GETFD) < 0)
        return NULL;
    flags = __fmodeflags(mode);
    if (flags & O_APPEND) {
        int fl = fcntl(fd, F_GETFL);
        if (fl >= 0 && !(fl & O_APPEND))
            fcntl(fd, F_SETFL, fl | O_APPEND);
    }
    if (flags & O_CLOEXEC)
        fcntl(fd, F_SETFD, FD_CLOEXEC);
    return __fdopen_flags(fd, flags);
}

static void release_buffer(FILE *f)
{
    if (f->flags & F_MYBUF) {
        free(f->buf - UNGET);
        f->buf = NULL;
        f->bufsize = 0;
        f->flags &= ~F_MYBUF;
    }
}

int fclose(FILE *f)
{
    int r, e;

    FLOCK(f);
    r = __fflush_one(f);
    e = f->close ? f->close(f) : 0;
    if (e)
        r = EOF;
    if (f->tmpname) {
        unlink(f->tmpname);
        free(f->tmpname);
        f->tmpname = NULL;
    }
    release_buffer(f);
    if (f->flags & F_STATIC) {
        /* the standard streams stay in the list, marked unusable */
        f->flags |= F_NORD | F_NOWR;
        f->fd = -1;
        f->rpos = f->rend = NULL;
        f->wbase = f->wpos = f->wend = NULL;
        FUNLOCK(f);
        return r;
    }
    FUNLOCK(f);
    __file_unlink(f);
    free(f);
    return r;
}

int fcloseall(void)
{
    FILE *f, *n;

    for (f = __stdio_head; f; f = n) {
        n = f->next;
        if (!(f->flags & F_STATIC))
            fclose(f);
    }
    return 0;
}

FILE *freopen(const char *path, const char *mode, FILE *f)
{
    int flags = __fmodeflags(mode), fd;
    unsigned keep;

    FLOCK(f);
    keep = f->flags & (F_STATIC | F_UNBUF);
    __fflush_one(f);
    if (!path) {
        /* change the mode of the same descriptor */
        int fl = fcntl(f->fd, F_GETFL);
        if (fl < 0)
            goto fail;
        if (flags & O_APPEND)
            fcntl(f->fd, F_SETFL, fl | O_APPEND);
        fd = f->fd;
    } else {
        if (f->close)
            f->close(f);
        fd = open(path, flags, 0666);
        if (fd < 0) {
            f->fd = -1;
            goto fail;
        }
        if (f->flags & F_STATIC) {
            /* keep the standard descriptor numbers */
            int want = f == stdin ? 0 : f == stdout ? 1 : 2;
            if (fd != want) {
                dup2(fd, want);
                close(fd);
                fd = want;
            }
        }
    }
    f->fd = fd;
    f->flags = keep;
    if ((flags & O_ACCMODE) == O_RDONLY)
        f->flags |= F_NOWR;
    else if ((flags & O_ACCMODE) == O_WRONLY)
        f->flags |= F_NORD;
    if (flags & O_APPEND)
        f->flags |= F_APP;
    f->rpos = f->rend = NULL;
    f->wbase = f->wpos = f->wend = NULL;
    f->lbf = -1;
    f->read = __stdio_read;
    f->write = __stdio_write;
    f->seek = __stdio_seek;
    f->close = __stdio_close;
    FUNLOCK(f);
    return f;
fail:
    FUNLOCK(f);
    fclose(f);
    return NULL;
}

int fileno(FILE *f)
{
    if (f->fd < 0) {
        errno = EBADF;
        return -1;
    }
    return f->fd;
}

int feof(FILE *f)
{
    return !!(f->flags & F_EOF);
}

int ferror(FILE *f)
{
    return !!(f->flags & F_ERR);
}

void clearerr(FILE *f)
{
    f->flags &= ~(F_EOF | F_ERR);
}

int setvbuf(FILE *f, char *buf, int mode, size_t size)
{
    if (mode != _IONBF && mode != _IOLBF && mode != _IOFBF)
        return EOF;
    FLOCK(f);
    __fflush_one(f);
    release_buffer(f);
    f->flags &= ~F_UNBUF;
    f->flags |= F_SVB;
    f->lbf = mode == _IOLBF ? '\n' : -1;
    if (mode == _IONBF) {
        f->flags |= F_UNBUF;
        f->buf = NULL;
        f->bufsize = 0;
    } else if (buf && size > UNGET) {
        f->buf = (unsigned char *) buf + UNGET;
        f->bufsize = size - UNGET;
    } else if (size > UNGET) {
        unsigned char *b = malloc(size + UNGET);
        if (b) {
            f->buf = b + UNGET;
            f->bufsize = size;
            f->flags |= F_MYBUF;
        }
    }
    f->rpos = f->rend = NULL;
    f->wbase = f->wpos = f->wend = NULL;
    FUNLOCK(f);
    return 0;
}

void setbuf(FILE *f, char *buf)
{
    setvbuf(f, buf, buf ? _IOFBF : _IONBF, BUFSIZ);
}

void setbuffer(FILE *f, char *buf, size_t size)
{
    setvbuf(f, buf, buf ? _IOFBF : _IONBF, size);
}

void setlinebuf(FILE *f)
{
    setvbuf(f, NULL, _IOLBF, 0);
}

#ifdef BUTOS_HOSTTEST
void flockfile(FILE *f)
{
    (void) f;
}

int ftrylockfile(FILE *f)
{
    (void) f;
    return 0;
}

void funlockfile(FILE *f)
{
    (void) f;
}
#else
void flockfile(FILE *f)
{
    if (f->owner != __self()) {
        __lock(&f->lock);
        f->owner = __self();
    }
    f->depth++;
}

int ftrylockfile(FILE *f)
{
    if (f->owner != __self()) {
        if (__sync_val_compare_and_swap(&f->lock, 0, 1) != 0)
            return -1;
        f->owner = __self();
    }
    f->depth++;
    return 0;
}

void funlockfile(FILE *f)
{
    /* It may have been "locked" before there were threads */
    if (f->owner != __self() || --f->depth > 0)
        return;
    f->owner = NULL;
    __unlock(&f->lock);
}

/* After a fork: the locks of the thread that called it are still its own */
void __stdio_reset_locks(void)
{
    for (FILE *f = __stdio_head; f; f = f->next) {
        if (f->owner == __self()) {
            f->lock = 1;
            continue;
        }
        f->lock = f->depth = 0;
        f->owner = NULL;
    }
}
#endif

size_t __fbufsize(FILE *f)
{
    return f->bufsize;
}

size_t __fpending(FILE *f)
{
    return f->wend ? (size_t) (f->wpos - f->wbase) : 0;
}

int __freading(FILE *f)
{
    return (f->flags & F_NOWR) || f->rpos;
}

int __fwriting(FILE *f)
{
    return (f->flags & F_NORD) || f->wend;
}

int __freadable(FILE *f)
{
    return !(f->flags & F_NORD);
}

int __fwritable(FILE *f)
{
    return !(f->flags & F_NOWR);
}

int __flbf(FILE *f)
{
    return f->lbf >= 0;
}

void __fpurge(FILE *f)
{
    f->wpos = f->wbase;
    if (f->rpos)
        f->rpos = f->rend;
}

int fpurge(FILE *f)
{
    __fpurge(f);
    return 0;
}

void __fseterr(FILE *f)
{
    f->flags |= F_ERR;
}

size_t __freadahead(FILE *f)
{
    return f->rend ? (size_t) (f->rend - f->rpos) : 0;
}

const char *__freadptr(FILE *f, size_t *size)
{
    if (f->rpos == f->rend)
        return NULL;
    *size = (size_t) (f->rend - f->rpos);
    return (const char *) f->rpos;
}

void __freadptrinc(FILE *f, size_t n)
{
    f->rpos += n;
}
