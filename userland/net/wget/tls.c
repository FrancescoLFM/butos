/*
 * TLS for wget, on top of Mbed TLS (ports/mbedtls, doc/tls.md): TLS 1.2 and
 * 1.3, the server must have a certificate for its name, valid now and signed
 * by one of the authorities in ca_file.
 */
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>
#include "conn.h"
#include "netutil.h"

struct tls {
    int fd;
    int saved_errno;            /* of the last failed system call */
    mbedtls_ssl_context ssl;
};

const char *ca_file = CA_FILE_DEFAULT;
int check_certificate = 1;

/* The same for every connection */
static mbedtls_ssl_config conf;
static mbedtls_x509_crt authorities;
static char message[512];

/* Text for an error of the library, or of the system call behind it */
static const char *reason(struct tls *t, int r)
{
    if ((r == MBEDTLS_ERR_NET_RECV_FAILED || r == MBEDTLS_ERR_NET_SEND_FAILED) && t->saved_errno)
        return net_strerror(t->saved_errno);
    if (r == MBEDTLS_ERR_SSL_CONN_EOF)
        return "the connection was closed before the end";
    mbedtls_strerror(r, message, sizeof(message));
    return message;
}

static int send_socket(void *arg, const unsigned char *buf, size_t n)
{
    struct tls *t = arg;
    ssize_t r;

    do {
        r = write(t->fd, buf, n);
    } while (r < 0 && errno == EINTR);
    t->saved_errno = errno;
    return r < 0 ? MBEDTLS_ERR_NET_SEND_FAILED : (int) r;
}

static int recv_socket(void *arg, unsigned char *buf, size_t n)
{
    struct tls *t = arg;
    ssize_t r;

    do {
        r = read(t->fd, buf, n);
    } while (r < 0 && errno == EINTR);
    t->saved_errno = errno;
    return r < 0 ? MBEDTLS_ERR_NET_RECV_FAILED : (int) r;
}

/* What is shared by the connections, once: NULL or what is wrong */
static const char *init(void)
{
    static int done;
    int r;

    if (done)
        return NULL;
    /* Seeds the generator of the library from /dev/urandom */
    if (psa_crypto_init() != PSA_SUCCESS)
        return "can't start the cryptography library";
    mbedtls_x509_crt_init(&authorities);
    if (check_certificate) {
        errno = 0;
        /* Positive: the number of certificates that it couldn't understand */
        r = mbedtls_x509_crt_parse_file(&authorities, ca_file);
        if (r < 0 || authorities.version == 0) {
            snprintf(message, sizeof(message), "can't read the certificates of the authorities in %s%s%s", ca_file,
                     errno ? ": " : "", errno ? strerror(errno) : "");
            mbedtls_x509_crt_free(&authorities);
            return message;
        }
    }
    mbedtls_ssl_config_init(&conf);
    r = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT);
    if (r != 0)
        return reason(NULL, r);
    mbedtls_ssl_conf_min_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_authmode(&conf, check_certificate ? MBEDTLS_SSL_VERIFY_REQUIRED : MBEDTLS_SSL_VERIFY_NONE);
    mbedtls_ssl_conf_ca_chain(&conf, &authorities, NULL);
    done = 1;
    return NULL;
}

struct tls *tls_open(int fd, const char *host, const char **why)
{
    struct tls *t;
    char name[256];
    size_t n;
    uint32_t flags;
    int r;

    *why = init();
    if (*why != NULL)
        return NULL;
    t = calloc(1, sizeof(*t));
    if (t == NULL) {
        *why = strerror(errno);
        return NULL;
    }
    t->fd = fd;
    /* Certificates never have the dot that ends a complete name */
    n = (size_t) snprintf(name, sizeof(name), "%s", host);
    if (n > 1 && n < sizeof(name) && name[n - 1] == '.')
        name[n - 1] = '\0';

    mbedtls_ssl_init(&t->ssl);
    r = mbedtls_ssl_setup(&t->ssl, &conf);
    if (r == 0)
        r = mbedtls_ssl_set_hostname(&t->ssl, name);
    if (r == 0) {
        mbedtls_ssl_set_bio(&t->ssl, t, send_socket, recv_socket, NULL);
        do {
            r = mbedtls_ssl_handshake(&t->ssl);
        } while (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE);
    }
    if (r == 0)
        return t;

    flags = mbedtls_ssl_get_verify_result(&t->ssl);
    if (check_certificate && flags != 0 && flags != 0xFFFFFFFF) {
        /* One reason per line: only the first */
        n = (size_t) snprintf(message, sizeof(message), "certificate not accepted: ");
        mbedtls_x509_crt_verify_info(message + n, sizeof(message) - n, "", flags);
        message[strcspn(message, "\n")] = '\0';
        *why = message;
    } else {
        *why = reason(t, r);
    }
    mbedtls_ssl_free(&t->ssl);
    free(t);
    return NULL;
}

int tls_read(struct tls *t, void *buf, size_t n, const char **why)
{
    int r;

    do {
        r = mbedtls_ssl_read(&t->ssl, buf, n);
    } while (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE);
    if (r > 0)
        return r;
    /* Only a close_notify is the end of the data: anybody can close the connection */
    if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
        return 0;
    *why = reason(t, r == 0 ? MBEDTLS_ERR_SSL_CONN_EOF : r);
    return -1;
}

int tls_write(struct tls *t, const void *buf, size_t n, const char **why)
{
    int r;

    do {
        r = mbedtls_ssl_write(&t->ssl, buf, n);
    } while (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE);
    if (r < 0)
        *why = reason(t, r);
    return r < 0 ? -1 : r;
}

void tls_close(struct tls *t)
{
    mbedtls_ssl_close_notify(&t->ssl);
    mbedtls_ssl_free(&t->ssl);
    free(t);
}
