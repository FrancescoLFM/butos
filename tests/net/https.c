/* wget over TLS, against a server made with the same library: both protocol
   versions, and everything that must be refused */

#include "tcp.h"
#include "certs.h"
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>
#include <psa/crypto.h>

#define BIG     300000

enum { P_TLS13 = 8443, P_TLS12, P_EXPIRED, P_SELF, P_MUTE, P_PLAIN };

static pid_t servers[6], test_pid;

static void cleanup(void)
{
    for (int i = 0; getpid() == test_pid && i < 6; i++)
        if (servers[i] > 0)
            kill(servers[i], SIGKILL);
}

static int sh(const char *cmd)
{
    int st = system(cmd);

    CHECK(WIFEXITED(st));
    return WEXITSTATUS(st);
}

/* ---- server ---- */

static int bio_send(void *fd, const unsigned char *buf, size_t n)
{
    ssize_t r = write(*(int *) fd, buf, n);

    return r < 0 ? MBEDTLS_ERR_NET_SEND_FAILED : (int) r;
}

static int bio_recv(void *fd, unsigned char *buf, size_t n)
{
    ssize_t r = read(*(int *) fd, buf, n);

    return r < 0 ? MBEDTLS_ERR_NET_RECV_FAILED : (int) r;
}

static void put(mbedtls_ssl_context *ssl, const void *data, size_t n)
{
    const unsigned char *p = data;

    while (n > 0) {
        int r = mbedtls_ssl_write(ssl, p, n);

        if (r <= 0)
            return;
        p += r;
        n -= (size_t) r;
    }
}

static void answer(mbedtls_ssl_context *ssl, int port)
{
    static unsigned char big[BIG];
    char req[2048], text[256], path[64];
    size_t n = 0;
    int r;

    req[0] = '\0';
    while (strstr(req, "\r\n\r\n") == NULL && n + 1 < sizeof(req)) {
        r = mbedtls_ssl_read(ssl, (unsigned char *) req + n, sizeof(req) - 1 - n);
        if (r <= 0)
            return;
        n += (size_t) r;
        req[n] = '\0';
    }
    path[0] = '\0';
    sscanf(req, "GET %63s", path);
#define ANSWER(s) put(ssl, s, strlen(s))
    if (strcmp(path, "/big") == 0) {
        for (int i = 0; i < BIG; i++)
            big[i] = PATTERN(i);
        snprintf(text, sizeof(text), "HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n", BIG);
        ANSWER(text);
        put(ssl, big, BIG);
    } else if (strcmp(path, "/version") == 0) {
        /* Also checks the port in Host: */
        snprintf(text, sizeof(text), "\r\nHost: localhost:%d\r\n", port);
        CHECK(strstr(req, text) != NULL);
        snprintf(text, sizeof(text), "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n7\r\n%s\r\n1\r\n\n\r\n0\r\n\r\n",
                 mbedtls_ssl_get_version(ssl));
        ANSWER(text);
    } else if (strcmp(path, "/dir/there") == 0) {
        ANSWER("HTTP/1.1 302 Found\r\nLocation: ../version\r\n\r\n");
    } else if (strcmp(path, "/other") == 0) {
        ANSWER("HTTP/1.1 302 Found\r\nLocation: //localhost:8444/version\r\n\r\n");
    } else if (strcmp(path, "/end") == 0 || strcmp(path, "/cut") == 0) {
        /* No length: only the end of the TLS connection tells that it's all */
        ANSWER("HTTP/1.1 200 OK\r\n\r\nhello\n");
        if (path[1] == 'c')
            return;
    } else {
        ANSWER("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n");
    }
    mbedtls_ssl_close_notify(ssl);
}

static int serve(int port, int lfd)
{
    const char *pem = port == P_EXPIRED ? expired_pem : port == P_SELF ? self_pem : good_pem;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt crt;
    mbedtls_pk_context key;

    CHECK_EQ(psa_crypto_init(), PSA_SUCCESS);
    mbedtls_x509_crt_init(&crt);
    mbedtls_pk_init(&key);
    mbedtls_ssl_config_init(&conf);
    CHECK_EQ(mbedtls_x509_crt_parse(&crt, (const unsigned char *) pem, strlen(pem) + 1), 0);
    CHECK_EQ(mbedtls_pk_parse_key(&key, (const unsigned char *) key_pem, sizeof(key_pem), NULL, 0), 0);
    CHECK_EQ(mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
                                         MBEDTLS_SSL_PRESET_DEFAULT), 0);
    CHECK_EQ(mbedtls_ssl_conf_own_cert(&conf, &crt, &key), 0);
    if (port == P_TLS12)
        mbedtls_ssl_conf_max_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_2);

    for (;;) {
        int fd = accept(lfd, NULL, NULL);
        mbedtls_ssl_context ssl;

        CHECK(fd >= 0);
        if (port == P_MUTE) {
            sleep(5);
        } else if (port == P_PLAIN) {
            write_all(fd, "HTTP/1.1 400 Bad Request\r\n\r\n", 28);
        } else {
            mbedtls_ssl_init(&ssl);
            CHECK_EQ(mbedtls_ssl_setup(&ssl, &conf), 0);
            mbedtls_ssl_set_bio(&ssl, &fd, bio_send, bio_recv, NULL);
            if (mbedtls_ssl_handshake(&ssl) == 0)
                answer(&ssl, port);
            mbedtls_ssl_free(&ssl);
        }
        close(fd);
    }
}

/* ---- client ---- */

#define TRUST "wget --ca-certificate=/tmp/tls/ca.pem "

static void check_big(const char *name)
{
    static unsigned char buf[BIG + 1];
    int fd = open(name, O_RDONLY);

    CHECK(fd >= 0);
    CHECK_EQ(read_all(fd, buf, sizeof(buf)), BIG);
    for (int i = 0; i < BIG; i++)
        CHECK_EQ(buf[i], PATTERN(i));
    close(fd);
}

int main(void)
{
    int fd;

    test_pid = getpid();
    atexit(cleanup);
    signal(SIGPIPE, SIG_IGN);
    for (int i = 0; i < 6; i++) {
        struct sockaddr_in a = in(INADDR_ANY, P_TLS13 + i);
        int lfd = socket(AF_INET, SOCK_STREAM, 0);

        CHECK(lfd >= 0);
        CHECK_EQ(bind(lfd, SA(&a), sizeof(a)), 0);
        CHECK_EQ(listen(lfd, 5), 0);
        servers[i] = fork();
        CHECK(servers[i] >= 0);
        if (servers[i] == 0)
            _exit(serve(P_TLS13 + i, lfd));
        close(lfd);
    }
    CHECK_EQ(sh("rm -rf /tmp/tls && mkdir /tmp/tls"), 0);
    CHECK_EQ(chdir("/tmp/tls"), 0);
    fd = open("ca.pem", O_WRONLY | O_CREAT | O_EXCL, 0644);
    CHECK(fd >= 0);
    write_all(fd, ca_pem, strlen(ca_pem));
    close(fd);

    /* Both versions, by name and by address */
    CHECK_EQ(sh("test \"$(" TRUST "-qO - https://localhost:8443/version)\" = TLSv1.3"), 0);
    CHECK_EQ(sh("test \"$(" TRUST "-qO - https://localhost:8444/version)\" = TLSv1.2"), 0);
    CHECK_EQ(sh(TRUST "-q -O a https://127.0.0.1:8443/big"), 0);
    check_big("a");
    CHECK_EQ(sh(TRUST "-q -O b HTTPS://LOCALHOST:8444/big"), 0);
    check_big("b");

    /* Redirections stay on TLS */
    CHECK_EQ(sh("test \"$(" TRUST "-qO - https://localhost:8443/dir/there)\" = TLSv1.3"), 0);
    CHECK_EQ(sh("test \"$(" TRUST "-qO - https://localhost:8443/other)\" = TLSv1.2"), 0);
    CHECK_EQ(sh(TRUST "-q https://localhost:8443/none 2> /dev/null"), 8);

    /* An end that wasn't announced may be an attack */
    CHECK_EQ(sh("test \"$(" TRUST "-qO - https://localhost:8443/end)\" = hello"), 0);
    CHECK_EQ(sh(TRUST "-q -O c https://localhost:8443/cut 2> /dev/null"), 4);
    CHECK_EQ(sh("test \"$(" TRUST "-qO - https://localhost:8444/end)\" = hello"), 0);
    CHECK_EQ(sh(TRUST "-q -O c https://localhost:8444/cut 2> /dev/null"), 4);

    /* Unknown authority, wrong name, expired, signed by itself: nothing is asked to the server */
    CHECK_EQ(sh("wget -O bad https://localhost:8443/version 2>&1 | grep -q 'not correctly signed'"), 0);
    CHECK_EQ(sh("wget -q -O bad https://localhost:8443/version 2> /dev/null"), 5);
    CHECK_EQ(sh("wget -q -O bad https://localhost:8444/version 2> /dev/null"), 5);
    CHECK_EQ(sh(TRUST "-O bad https://127.0.0.2:8443/version 2>&1 | grep -q 'does not match'"), 0);
    CHECK_EQ(sh(TRUST "-q -O bad https://127.0.0.2:8443/version 2> /dev/null"), 5);
    CHECK_EQ(sh(TRUST "-O bad https://localhost:8445/version 2>&1 | grep -q 'expired'"), 0);
    CHECK_EQ(sh(TRUST "-q -O bad https://localhost:8445/version 2> /dev/null"), 5);
    CHECK_EQ(sh(TRUST "-q -O bad https://localhost:8446/version 2> /dev/null"), 5);
    CHECK_EQ(sh("test ! -s bad"), 0);
    CHECK_EQ(sh("wget --ca-certificate=/none -q -O bad https://localhost:8443/version 2> /dev/null"), 5);
    CHECK_EQ(sh("test \"$(wget --no-check-certificate -qO - https://localhost:8446/version)\" = TLSv1.3"), 0);

    /* Servers that don't speak TLS */
    CHECK_EQ(sh(TRUST "-q -T 1 -O bad https://localhost:8447/ 2>&1 | grep -q 'timed out'"), 0);
    CHECK_EQ(sh(TRUST "-q -O bad https://localhost:8448/ 2> /dev/null"), 5);
    CHECK_EQ(chdir("/"), 0);
    CHECK_EQ(sh("rm -r /tmp/tls"), 0);
    return 0;
}
