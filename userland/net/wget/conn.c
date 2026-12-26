#include "conn.h"
#include "netutil.h"

const char *net_strerror(int e)
{
    return strerror(e == EAGAIN ? ETIMEDOUT : e);
}

int conn_open(struct conn *c, const char *host, const char *port, int https, int secs, const char **why)
{
    memset(c, 0, offsetof(struct conn, buf));
    c->fd = net_connect(host, port, SOCK_STREAM, secs, why);
    if (c->fd < 0)
        return CONN_NETWORK;
    if (https) {
        c->tls = tls_open(c->fd, host, why);
        if (c->tls == NULL) {
            close(c->fd);
            return CONN_TLS;
        }
    }
    return CONN_OK;
}

int conn_write(struct conn *c, const void *buf, size_t n)
{
    const char *p = buf;

    while (n > 0) {
        ssize_t r;

        if (c->tls != NULL) {
            r = tls_write(c->tls, p, n, &c->error);
        } else {
            r = write(c->fd, p, n);
            if (r < 0)
                c->error = net_strerror(errno);
        }
        if (r < 0)
            return -1;
        p += r;
        n -= (size_t) r;
    }
    return 0;
}

/* More data in the buffer, which is empty: 0 if there is none */
static int fill(struct conn *c)
{
    ssize_t r;

    if (c->eof || c->error != NULL)
        return 0;
    if (c->tls != NULL) {
        r = tls_read(c->tls, c->buf, sizeof(c->buf), &c->error);
    } else {
        r = read(c->fd, c->buf, sizeof(c->buf));
        if (r < 0)
            c->error = net_strerror(errno);
    }
    if (r == 0)
        c->eof = 1;
    c->pos = 0;
    c->len = r > 0 ? (size_t) r : 0;
    return r > 0;
}

size_t conn_read(struct conn *c, void *buf, size_t n)
{
    char *out = buf;
    size_t done = 0;

    while (done < n && (c->pos < c->len || fill(c))) {
        size_t k = c->len - c->pos < n - done ? c->len - c->pos : n - done;

        memcpy(out + done, c->buf + c->pos, k);
        c->pos += k;
        done += k;
    }
    return done;
}

int conn_line(struct conn *c, char *line, size_t size)
{
    size_t n = 0;

    for (;;) {
        char ch;

        if (c->pos == c->len && !fill(c))
            return -1;
        ch = (char) c->buf[c->pos++];
        if (ch == '\n')
            break;
        if (n + 1 >= size || ch == '\0')
            return -1;
        line[n++] = ch;
    }
    if (n > 0 && line[n - 1] == '\r')
        n--;
    line[n] = '\0';
    return 0;
}

void conn_close(struct conn *c)
{
    if (c->tls != NULL)
        tls_close(c->tls);
    close(c->fd);
}
