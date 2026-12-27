/* A connection to a web server, plain or TLS, read through a buffer */
#ifndef CONN_H
#define CONN_H

#include <stddef.h>

struct tls;

struct conn {
    int fd;
    struct tls *tls;            /* NULL: not encrypted */
    size_t pos, len;
    int eof;                    /* the end of the data was reached, and announced */
    const char *error;          /* why reading stopped, NULL if it's just the end */
    unsigned char buf[16384];
};

/* What conn_open found wrong */
enum { CONN_OK, CONN_NETWORK, CONN_TLS };

/* Certificates are checked against the authorities of this file */
#define CA_FILE_DEFAULT "/etc/ssl/cert.pem"
extern const char *ca_file;
extern int check_certificate;

/* Connects; secs limits every wait. *why tells what went wrong */
int conn_open(struct conn *c, const char *host, const char *port, int https, int secs, const char **why);
/* 0, or -1 with the reason in c->error */
int conn_write(struct conn *c, const void *buf, size_t n);
/* Bytes read: less than n only at the end or after an error (c->error) */
size_t conn_read(struct conn *c, void *buf, size_t n);
/* A line without its end: -1 at the end of the data, after an error or if it's too long */
int conn_line(struct conn *c, char *line, size_t size);
void conn_close(struct conn *c);

/* tls.c. The transport under a struct conn: like read and write, *why set when -1 */
struct tls *tls_open(int fd, const char *host, const char **why);
int tls_read(struct tls *t, void *buf, size_t n, const char **why);
int tls_write(struct tls *t, const void *buf, size_t n, const char **why);
void tls_close(struct tls *t);

/* strerror, for a socket with a time limit */
const char *net_strerror(int e);

#endif
