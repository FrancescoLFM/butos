/* stdio character, block and line I/O, positioning */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <unistd.h>
#include "stdio_impl.h"

int fgetc(FILE *f)
{
    return getc_fast(f);
}

int getc(FILE *f)
{
    return getc_fast(f);
}

int getc_unlocked(FILE *f)
{
    return getc_fast(f);
}

int getchar(void)
{
    return getc_fast(stdin);
}

int getchar_unlocked(void)
{
    return getc_fast(stdin);
}

int ungetc(int c, FILE *f)
{
    unsigned char *base;

    if (c == EOF)
        return EOF;
    if (!f->rpos && __toread(f))
        return EOF;
    base = RBUF(f);
    if (f->rpos > base && f->rpos[-1] == (unsigned char) c) {
        /* the byte is still in the buffer (also works for read-only strings) */
        f->rpos--;
    } else {
        if (f->rpos <= base - UNGET)
            return EOF;
        *--f->rpos = (unsigned char) c;
    }
    f->flags &= ~F_EOF;
    return (unsigned char) c;
}

int fputc(int c, FILE *f)
{
    unsigned char ch = (unsigned char) c;

    if (f->wpos != f->wend && f->wend && ch != f->lbf) {
        *f->wpos++ = ch;
        return ch;
    }
    return __fwritex(&ch, 1, f) == 1 ? ch : EOF;
}

int putc(int c, FILE *f)
{
    return fputc(c, f);
}

int putc_unlocked(int c, FILE *f)
{
    return fputc(c, f);
}

int putchar(int c)
{
    return fputc(c, stdout);
}

int putchar_unlocked(int c)
{
    return fputc(c, stdout);
}

int fputs(const char *s, FILE *f)
{
    size_t n = strlen(s);
    return __fwritex((const unsigned char *) s, n, f) == n ? 0 : EOF;
}

int puts(const char *s)
{
    if (fputs(s, stdout) == EOF || fputc('\n', stdout) == EOF)
        return EOF;
    return 0;
}

int getw(FILE *f)
{
    int x;
    return fread(&x, sizeof x, 1, f) ? x : EOF;
}

int putw(int x, FILE *f)
{
    return fwrite(&x, sizeof x, 1, f) ? 0 : EOF;
}

size_t fwrite(const void *restrict p, size_t size, size_t n, FILE *restrict f)
{
    size_t total = size * n;

    if (!size || !n)
        return 0;
    if (total / size != n) {
        f->flags |= F_ERR;
        errno = EOVERFLOW;
        return 0;
    }
    return __fwritex(p, total, f) / size;
}

size_t fread(void *restrict p, size_t size, size_t n, FILE *restrict f)
{
    unsigned char *d = p;
    size_t total = size * n, left = total;

    if (!size || !n)
        return 0;
    if (total / size != n) {
        f->flags |= F_ERR;
        return 0;
    }
    if (!f->rpos && __toread(f))
        return 0;
    if (f->wend && __toread(f))
        return 0;
    /* first what is buffered */
    if (f->rpos != f->rend) {
        size_t k = (size_t) (f->rend - f->rpos);
        if (k > left)
            k = left;
        memcpy(d, f->rpos, k);
        f->rpos += k;
        d += k;
        left -= k;
    }
    while (left) {
        if (f->flags & F_EOF)
            break;
        if (left >= RBUFSIZE(f) && RBUFSIZE(f) > 1) {
            /* large reads bypass the buffer */
            size_t r;
            if (f == stdin)
                fflush(stdout);
            r = f->read(f, d, left);
            if (!r)
                break;
            d += r;
            left -= r;
        } else {
            int c = __uflow(f);
            size_t k;
            if (c == EOF)
                break;
            *d++ = (unsigned char) c;
            left--;
            k = (size_t) (f->rend - f->rpos);
            if (k > left)
                k = left;
            memcpy(d, f->rpos, k);
            f->rpos += k;
            d += k;
            left -= k;
        }
    }
    return (total - left) / size;
}

char *fgets(char *restrict s, int n, FILE *restrict f)
{
    char *p = s;

    if (n <= 0) {
        errno = EINVAL;
        return NULL;
    }
    if (n == 1) {
        *s = 0;
        return s;
    }
    n--;
    while (n) {
        if (f->rpos != f->rend) {
            unsigned char *nl;
            size_t k = (size_t) (f->rend - f->rpos);
            if (k > (size_t) n)
                k = (size_t) n;
            nl = memchr(f->rpos, '\n', k);
            if (nl)
                k = (size_t) (nl - f->rpos) + 1;
            memcpy(p, f->rpos, k);
            f->rpos += k;
            p += k;
            n -= (int) k;
            if (nl)
                break;
        } else {
            int c = __uflow(f);
            if (c == EOF) {
                if (p == s || (f->flags & F_ERR))
                    return NULL;
                break;
            }
            *p++ = (char) c;
            n--;
            if (c == '\n')
                break;
        }
    }
    *p = 0;
    return s;
}

ssize_t getdelim(char **restrict lineptr, size_t *restrict size, int delim, FILE *restrict f)
{
    size_t len = 0;

    if (!lineptr || !size) {
        errno = EINVAL;
        f->flags |= F_ERR;
        return -1;
    }
    if (!*lineptr)
        *size = 0;
    for (;;) {
        unsigned char *z;
        size_t k;
        int c;

        if (f->rpos != f->rend) {
            z = memchr(f->rpos, delim, (size_t) (f->rend - f->rpos));
            k = z ? (size_t) (z - f->rpos) + 1 : (size_t) (f->rend - f->rpos);
        } else {
            z = NULL;
            k = 0;
        }
        if (len + k + 2 > *size) {
            size_t ns = (len + k + 2) * 2;
            char *t;
            if (ns < 120)
                ns = 120;
            t = realloc(*lineptr, ns);
            if (!t) {
                f->flags |= F_ERR;
                return -1;
            }
            *lineptr = t;
            *size = ns;
        }
        if (k) {
            memcpy(*lineptr + len, f->rpos, k);
            f->rpos += k;
            len += k;
        }
        if (z)
            break;
        c = __uflow(f);
        if (c == EOF) {
            if (!len || (f->flags & F_ERR))
                return -1;
            break;
        }
        (*lineptr)[len++] = (char) c;
        if (c == delim)
            break;
    }
    (*lineptr)[len] = 0;
    return (ssize_t) len;
}

ssize_t getline(char **restrict lineptr, size_t *restrict size, FILE *restrict f)
{
    return getdelim(lineptr, size, '\n', f);
}

int fseeko(FILE *f, off_t off, int whence)
{
    if (whence != SEEK_SET && whence != SEEK_CUR && whence != SEEK_END) {
        errno = EINVAL;
        return -1;
    }
    if (whence == SEEK_CUR && f->rpos)
        off -= (off_t) (f->rend - f->rpos);
    if (f->wend && f->wpos != f->wbase && __fflush_one(f))
        return -1;
    f->wbase = f->wpos = f->wend = NULL;
    if (!f->seek || f->seek(f, off, whence) < 0)
        return -1;
    f->rpos = f->rend = NULL;
    f->flags &= ~F_EOF;
    return 0;
}

int fseek(FILE *f, long off, int whence)
{
    return fseeko(f, (off_t) off, whence);
}

off_t ftello(FILE *f)
{
    off_t pos;

    if (!f->seek) {
        errno = ESPIPE;
        return -1;
    }
    if ((f->flags & F_APP) && f->wend && f->wpos != f->wbase)
        pos = f->seek(f, 0, SEEK_END);
    else
        pos = f->seek(f, 0, SEEK_CUR);
    if (pos < 0)
        return -1;
    if (f->rpos)
        pos -= (off_t) (f->rend - f->rpos);
    else if (f->wend)
        pos += (off_t) (f->wpos - f->wbase);
    return pos;
}

long ftell(FILE *f)
{
    off_t pos = ftello(f);
    if (pos > LONG_MAX) {
        errno = EOVERFLOW;
        return -1;
    }
    return (long) pos;
}

void rewind(FILE *f)
{
    fseeko(f, 0, SEEK_SET);
    f->flags &= ~F_ERR;
}

int fgetpos(FILE *restrict f, fpos_t *restrict pos)
{
    off_t p = ftello(f);
    if (p < 0)
        return -1;
    *pos = p;
    return 0;
}

int fsetpos(FILE *f, const fpos_t *pos)
{
    return fseeko(f, *pos, SEEK_SET);
}
