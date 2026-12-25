/* httpd and wget: with each other, and against raw requests and answers */

#include "tcp.h"
#include <sys/stat.h>

#define DIR_  "/tmp/www"
#define PORT  8088

static pid_t httpd_pid, test_pid;
static char buf[65536];

static void cleanup(void)
{
    if (getpid() == test_pid && httpd_pid > 0)
        kill(httpd_pid, SIGKILL);
}

static int sh(const char *cmd)
{
    int st = system(cmd);

    CHECK(WIFEXITED(st));
    return WEXITSTATUS(st);
}

/* Sends a raw request, everything that comes back until the end in buf */
static const char *request(const char *text)
{
    struct sockaddr_in a = in(INADDR_LOOPBACK, PORT);
    int fd = client(&a);
    size_t n;

    write_all(fd, text, strlen(text));
    n = read_all(fd, buf, sizeof(buf) - 1);
    buf[n] = '\0';
    close(fd);
    return buf;
}

static int status_of(const char *text)
{
    const char *r = request(text);

    CHECK(strncmp(r, "HTTP/1.1 ", 9) == 0);
    return atoi(r + 9);
}

static const char *body(void)
{
    char *p = strstr(buf, "\r\n\r\n");

    CHECK(p != NULL);
    return p + 4;
}

static void start_httpd(void)
{
    struct sockaddr_in a = in(INADDR_LOOPBACK, PORT);

    CHECK_EQ(sh("rm -rf " DIR_ " && mkdir -p " DIR_ "/sub '" DIR_ "/a b' " DIR_ "/site && cd " DIR_
                " && echo hello > hello.txt && echo secret > /tmp/secret && echo index > site/index.html"
                " && echo '<x>' > 'sub/<&>.txt' && echo odd > 'a b/100%.txt' && cp /bin/sh big.bin"), 0);
    httpd_pid = fork();
    CHECK(httpd_pid >= 0);
    if (httpd_pid == 0) {
        execlp("httpd", "httpd", "-f", "-p", "8088", DIR_, (char *) NULL);
        _exit(127);
    }
    for (int i = 0; i < 50; i++) {
        int fd = socket(AF_INET, SOCK_STREAM, 0), ok = connect(fd, SA(&a), sizeof(a)) == 0;

        close(fd);
        if (ok)
            return;
        usleep(100000);
    }
    CHECK(!"httpd started");
}

static void test_httpd(void)
{
    char text[8300], date[64], *p;

    CHECK_EQ(status_of("GET /hello.txt HTTP/1.0\r\n\r\n"), 200);
    CHECK(strstr(buf, "Content-Length: 6\r\n") != NULL && strstr(buf, "Content-Type: text/plain") != NULL);
    CHECK_EQ(strcmp(body(), "hello\n"), 0);
    p = strstr(buf, "Last-Modified: ");
    CHECK(p != NULL);
    snprintf(date, sizeof(date), "%.29s", p + 15);
    snprintf(text, sizeof(text), "GET /hello.txt HTTP/1.0\r\nIf-Modified-Since: %s\r\n\r\n", date);
    CHECK_EQ(status_of(text), 304);
    CHECK_EQ(*body(), 0);

    CHECK_EQ(status_of("HEAD /hello.txt HTTP/1.0\r\n\r\n"), 200);
    CHECK_EQ(*body(), 0);
    CHECK_EQ(status_of("GET /hello.txt HTTP/1.0\r\nRange: bytes=1-3\r\n\r\n"), 206);
    CHECK(strstr(buf, "Content-Range: bytes 1-3/6\r\n") != NULL);
    CHECK_EQ(strcmp(body(), "ell"), 0);
    CHECK_EQ(status_of("GET /hello.txt HTTP/1.0\r\nRange: bytes=-2\r\n\r\n"), 206);
    CHECK_EQ(strcmp(body(), "o\n"), 0);
    CHECK_EQ(status_of("GET /hello.txt HTTP/1.0\r\nRange: bytes=6-\r\n\r\n"), 416);

    /* Three requests on one connection, all sent together */
    request("GET /hello.txt HTTP/1.1\r\nHost: x\r\n\r\nGET /no HTTP/1.1\r\nHost: x\r\n\r\n"
            "GET /site/ HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n");
    CHECK(strstr(buf, "hello\nHTTP/1.1 404 ") != NULL);
    CHECK(strstr(buf, "\r\n\r\nindex\n") != NULL);

    /* Directories */
    CHECK_EQ(status_of("GET /sub HTTP/1.0\r\n\r\n"), 301);
    CHECK(strstr(buf, "Location: /sub/\r\n") != NULL);
    CHECK_EQ(status_of("GET //sub HTTP/1.0\r\n\r\n"), 301);
    CHECK(strstr(buf, "Location: /sub/\r\n") != NULL);
    CHECK_EQ(status_of("GET /sub/ HTTP/1.0\r\n\r\n"), 200);
    CHECK(strstr(buf, "<a href=\"./%3C%26%3E.txt\">&lt;&amp;&gt;.txt</a>") != NULL);
    CHECK_EQ(status_of("GET /a%20b/100%25.txt HTTP/1.0\r\n\r\n"), 200);
    CHECK_EQ(strcmp(body(), "odd\n"), 0);

    /* Not outside of the directory */
    CHECK_EQ(status_of("GET /../secret HTTP/1.0\r\n\r\n"), 400);
    CHECK_EQ(status_of("GET /sub/%2e%2E/../secret HTTP/1.0\r\n\r\n"), 400);
    CHECK_EQ(status_of("GET /..%2fsecret HTTP/1.0\r\n\r\n"), 400);
    CHECK_EQ(status_of("GET /hello.txt%00.html HTTP/1.0\r\n\r\n"), 400);
    CHECK_EQ(status_of("GET ../secret HTTP/1.0\r\n\r\n"), 400);

    CHECK_EQ(status_of("POST /hello.txt HTTP/1.1\r\nContent-Length: 4\r\n\r\nbody"), 405);
    CHECK_EQ(status_of("nonsense\r\n\r\n"), 400);
    CHECK_EQ(status_of("GET / HTTP/2.0\r\n\r\n"), 505);
    memset(text, 'a', sizeof(text));
    memcpy(text, "GET /", 5);
    text[sizeof(text) - 1] = '\0';
    CHECK_EQ(status_of(text), 414);
    memset(text, 'a', sizeof(text));
    memcpy(text, "GET / HTTP/1.1\r\nX: ", 19);
    text[sizeof(text) - 1] = '\0';
    CHECK_EQ(status_of(text), 431);
}

static void test_wget(void)
{
    pid_t pid[10];

    CHECK_EQ(sh("rm -rf /tmp/get && mkdir /tmp/get"), 0);
    CHECK_EQ(chdir("/tmp/get"), 0);
    CHECK_EQ(sh("wget -q http://localhost:8088/big.bin && cmp big.bin /bin/sh"), 0);
    CHECK_EQ(sh("wget -q localhost:8088/big.bin && cmp big.bin.1 /bin/sh"), 0);
    CHECK_EQ(sh("test \"$(wget -qO - http://localhost:8088/site)\" = index"), 0);
    CHECK_EQ(sh("wget -q 'http://localhost:8088/a b/100%25.txt' && test -f 100%.txt"), 0);
    CHECK_EQ(sh("wget -q http://localhost:8088/none 2> /dev/null"), 8);
    CHECK_EQ(sh("wget -q http://localhost:8089/ 2> /dev/null"), 4);
    CHECK_EQ(sh("wget -q https://localhost/ 2> /dev/null"), 1);

    /* Several at once */
    for (int i = 0; i < 10; i++) {
        pid[i] = fork();
        CHECK(pid[i] >= 0);
        if (pid[i] == 0)
            _exit(sh("wget -qO - http://localhost:8088/big.bin | cmp - /bin/sh"));
    }
    for (int i = 0; i < 10; i++)
        wait_ok(pid[i]);
    CHECK_EQ(chdir("/"), 0);
}

/* wget against an answer written here: its exit status, and the request it sent in buf */
static int against(const char *answer, const char *path, const char *expected)
{
    struct sockaddr_in a;
    int l = listener(&a, 5), c, st;
    char cmd[256];
    size_t n = 0;
    pid_t pid;

    snprintf(cmd, sizeof(cmd), "wget -q -T 5 -O /tmp/get/out 'http://127.0.0.1:%d%s' 2> /dev/null",
             ntohs(a.sin_port), path);
    pid = fork();
    CHECK(pid >= 0);
    if (pid == 0)
        _exit(sh(cmd));
    c = accept(l, NULL, NULL);
    CHECK(c >= 0);
    do {
        ssize_t r = read(c, buf + n, sizeof(buf) - 1 - n);

        CHECK(r > 0);
        n += (size_t) r;
        buf[n] = '\0';
    } while (strstr(buf, "\r\n\r\n") == NULL);
    write_all(c, answer, strlen(answer));
    close(c);
    CHECK_EQ(waitpid(pid, &st, 0), pid);
    close(l);
    if (expected != NULL) {
        char got[256];
        int fd = open("/tmp/get/out", O_RDONLY);

        n = read_all(fd, got, sizeof(got) - 1);
        got[n] = '\0';
        close(fd);
        CHECK_EQ(strcmp(got, expected), 0);
    }
    return WEXITSTATUS(st);
}

static void test_answers(void)
{
    CHECK_EQ(against("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                     "5\r\nhello\r\n7;x=y\r\n, world\r\n0\r\n\r\n", "/x#frag", "hello, world"), 0);
    CHECK(strncmp(buf, "GET /x HTTP/1.1\r\n", 17) == 0);
    CHECK_EQ(against("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhel", "/", NULL), 4);
    CHECK_EQ(against("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n", "/", NULL), 4);
    CHECK_EQ(against("HTTP/1.0 200 OK\r\n\r\nto the end", "/", "to the end"), 0);
    CHECK_EQ(against("HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nokay", "/", "ok"), 0);
    CHECK_EQ(against("HTTP/1.1 200 OK\r\nContent-Length: 20\r\n\r\nshort", "/", NULL), 4);
    CHECK_EQ(against("HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n", "/", NULL), 7);
    CHECK_EQ(against("HTTP/1.1 302 Found\r\nLocation: http://localhost:8088/hello.txt\r\n\r\n", "/", "hello\n"), 0);
    CHECK_EQ(against("HTTP/1.1 302 Found\r\nLocation: file:///etc/passwd\r\n\r\n", "/", NULL), 7);
    CHECK_EQ(against("garbage\r\n", "/", NULL), 7);
    CHECK_EQ(against("", "/", NULL), 7);
}

int main(void)
{
    test_pid = getpid();
    atexit(cleanup);
    start_httpd();
    test_httpd();
    test_wget();
    test_answers();
    CHECK_EQ(sh("rm -rf /tmp/www /tmp/get /tmp/secret"), 0);
    return 0;
}
