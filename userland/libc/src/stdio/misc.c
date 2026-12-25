/* perror, remove, popen/pclose, memory streams */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "stdio_impl.h"

void perror(const char *msg)
{
    const char *e = strerror(errno);

    if (msg && *msg)
        fprintf(stderr, "%s: %s\n", msg, e);
    else
        fprintf(stderr, "%s\n", e);
}

int remove(const char *path)
{
    int r = unlink(path);

    if (r < 0 && (errno == EISDIR || errno == EPERM)) {
        struct stat st;
        if (stat(path, &st) == 0 && S_ISDIR(st.st_mode))
            return rmdir(path);
        errno = EISDIR;
    }
    return r;
}

char *ctermid(char *s)
{
    static char buf[L_ctermid];
    if (!s)
        s = buf;
    strcpy(s, "/dev/tty");
    return s;
}

FILE *popen(const char *cmd, const char *mode)
{
    int fds[2], mine, theirs, target;
    int reading = *mode == 'r';
    pid_t pid;
    FILE *f, *o;

    if ((*mode != 'r' && *mode != 'w') || (mode[1] && mode[1] != 'e')) {
        errno = EINVAL;
        return NULL;
    }
    if (pipe(fds) < 0)
        return NULL;
    mine = reading ? fds[0] : fds[1];
    theirs = reading ? fds[1] : fds[0];
    target = reading ? 1 : 0;
    fcntl(mine, F_SETFD, FD_CLOEXEC);
    f = __fdopen_flags(mine, reading ? O_RDONLY : O_WRONLY);
    if (!f) {
        close(fds[0]);
        close(fds[1]);
        return NULL;
    }
    pid = fork();
    if (pid < 0) {
        close(theirs);
        fclose(f);
        return NULL;
    }
    if (pid == 0) {
        /* POSIX: streams of earlier popen calls are closed in the child */
        for (o = __stdio_head; o; o = o->next)
            if (o->pid > 0 && o->fd >= 0)
                close(o->fd);
        if (theirs != target) {
            dup2(theirs, target);
            close(theirs);
        } else {
            fcntl(theirs, F_SETFD, 0);
        }
        execl("/bin/sh", "sh", "-c", cmd, (char *) NULL);
        _exit(127);
    }
    close(theirs);
    f->pid = pid;
    return f;
}

int pclose(FILE *f)
{
    pid_t pid = f->pid;
    int status;

    if (pid <= 0) {
        errno = EINVAL;
        return -1;
    }
    fclose(f);
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR)
            return -1;
    return status;
}

/* ---- fmemopen ---- */

struct memfile {
    unsigned char *buf;
    size_t size;    /* capacity */
    size_t len;     /* current content length */
    size_t pos;
    int own;
};

static size_t mem_read(FILE *f, unsigned char *buf, size_t n)
{
    struct memfile *m = f->cookie;
    size_t k = m->len > m->pos ? m->len - m->pos : 0;

    if (k > n)
        k = n;
    memcpy(buf, m->buf + m->pos, k);
    m->pos += k;
    if (!k)
        f->flags |= F_EOF;
    return k;
}

static size_t mem_write(FILE *f, const unsigned char *buf, size_t n)
{
    struct memfile *m = f->cookie;
    size_t k;

    if (f->flags & F_APP)
        m->pos = m->len;
    k = m->size > m->pos ? m->size - m->pos : 0;
    if (k > n)
        k = n;
    memcpy(m->buf + m->pos, buf, k);
    m->pos += k;
    if (m->pos > m->len) {
        m->len = m->pos;
        /* keep the content NUL terminated when there is room */
        if (m->len < m->size)
            m->buf[m->len] = 0;
    }
    if (k < n)
        f->flags |= F_ERR;
    return k;
}

static off_t mem_seek(FILE *f, off_t off, int whence)
{
    struct memfile *m = f->cookie;
    off_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (off_t) m->pos : (off_t) m->len;

    if (base + off < 0 || (size_t) (base + off) > m->size) {
        errno = EINVAL;
        return -1;
    }
    m->pos = (size_t) (base + off);
    return (off_t) m->pos;
}

static int mem_close(FILE *f)
{
    struct memfile *m = f->cookie;

    if (m->own)
        free(m->buf);
    free(m);
    return 0;
}

FILE *fmemopen(void *restrict buf, size_t size, const char *restrict mode)
{
    struct memfile *m;
    int flags;
    FILE *f;

    if (!size || !strchr("rwa", *mode)) {
        errno = EINVAL;
        return NULL;
    }
    flags = __fmodeflags(mode);
    m = calloc(1, sizeof *m);
    if (!m)
        return NULL;
    if (!buf) {
        buf = calloc(1, size);
        if (!buf) {
            free(m);
            return NULL;
        }
        m->own = 1;
    }
    m->buf = buf;
    m->size = size;
    if (*mode == 'r')
        m->len = size;
    else if (*mode == 'a')
        m->len = m->pos = strnlen(buf, size);
    else {
        m->buf[0] = 0;
        m->len = 0;
    }
    f = __fdopen_flags(-1, flags);
    if (!f) {
        if (m->own)
            free(m->buf);
        free(m);
        return NULL;
    }
    f->cookie = m;
    f->read = mem_read;
    f->write = mem_write;
    f->seek = mem_seek;
    f->close = mem_close;
    f->flags |= F_SVB;
    return f;
}

/* ---- open_memstream ---- */

struct memstream {
    char **bufp;
    size_t *sizep;
    char *buf;
    size_t cap, len, pos;
};

static size_t ms_write(FILE *f, const unsigned char *buf, size_t n)
{
    struct memstream *m = f->cookie;

    if (m->pos + n + 1 > m->cap) {
        size_t nc = (m->pos + n + 1) * 2;
        char *t = realloc(m->buf, nc);
        if (!t) {
            f->flags |= F_ERR;
            return 0;
        }
        memset(t + m->cap, 0, nc - m->cap);
        m->buf = t;
        m->cap = nc;
    }
    memcpy(m->buf + m->pos, buf, n);
    m->pos += n;
    if (m->pos > m->len)
        m->len = m->pos;
    m->buf[m->len] = 0;
    *m->bufp = m->buf;
    *m->sizep = m->pos < m->len ? m->pos : m->len;
    return n;
}

static off_t ms_seek(FILE *f, off_t off, int whence)
{
    struct memstream *m = f->cookie;
    off_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (off_t) m->pos : (off_t) m->len;

    if (base + off < 0) {
        errno = EINVAL;
        return -1;
    }
    m->pos = (size_t) (base + off);
    if (m->pos + 1 > m->cap) {
        char *t = realloc(m->buf, m->pos + 1);
        if (!t)
            return -1;
        memset(t + m->cap, 0, m->pos + 1 - m->cap);
        m->buf = t;
        m->cap = m->pos + 1;
        *m->bufp = t;
    }
    *m->sizep = m->pos < m->len ? m->pos : m->len;
    return (off_t) m->pos;
}

static int ms_close(FILE *f)
{
    free(f->cookie);
    return 0;
}

FILE *open_memstream(char **bufp, size_t *sizep)
{
    struct memstream *m = calloc(1, sizeof *m);
    FILE *f;

    if (!m)
        return NULL;
    m->buf = calloc(1, 64);
    if (!m->buf) {
        free(m);
        return NULL;
    }
    m->cap = 64;
    m->bufp = bufp;
    m->sizep = sizep;
    *bufp = m->buf;
    *sizep = 0;
    f = __fdopen_flags(-1, O_WRONLY);
    if (!f) {
        free(m->buf);
        free(m);
        return NULL;
    }
    f->cookie = m;
    f->write = ms_write;
    f->seek = ms_seek;
    f->close = ms_close;
    f->read = NULL;
    f->flags |= F_SVB;
    return f;
}
