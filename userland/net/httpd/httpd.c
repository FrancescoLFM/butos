/*
 * httpd - serve a directory with HTTP
 *
 *   httpd [-fv] [-a address] [-p port] [directory]
 *
 *   -f  stay in the foreground
 *   -v  log the requests on the standard error (with -f)
 *
 * The directory is /var/www and the port 80 unless told otherwise. GET and
 * HEAD of files (also partial, and only if modified), index.html or a list
 * of the files for directories, persistent connections. Every client has its
 * own process. Requests can't leave the directory with "..", but symbolic
 * links in it are followed.
 */
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <limits.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include "netutil.h"

#define CLIENTS_MAX     32
#define LINE_SIZE       4096
#define HEADERS_MAX     100
#define REQUEST_SECS    30      /* to send a request, also while idle */
#define SEND_SECS       60      /* without the client accepting data */

static char root[PATH_MAX];
static int verbose;

struct request {
    char method[16];
    char path[LINE_SIZE];       /* decoded, starts with '/' */
    int head;
    int keep;
    int has_body;
    char range[64];
    char since[64];
};

struct client {
    int fd;
    char name[INET_ADDRSTRLEN];
};

/* ---- answers ---- */

static int send_all(int fd, const void *data, size_t n)
{
    const char *p = data;

    while (n > 0) {
        ssize_t r = send(fd, p, n, MSG_NOSIGNAL);

        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return -1;
        p += r;
        n -= (size_t) r;
    }
    return 0;
}

static const char *reason(int status)
{
    switch (status) {
    case 200: return "OK";
    case 206: return "Partial Content";
    case 301: return "Moved Permanently";
    case 304: return "Not Modified";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 414: return "URI Too Long";
    case 416: return "Range Not Satisfiable";
    case 431: return "Request Header Fields Too Large";
    case 505: return "HTTP Version Not Supported";
    default:  return "Internal Server Error";
    }
}

static void http_date(char *buf, size_t size, time_t t)
{
    struct tm tm;

    strftime(buf, size, "%a, %d %b %Y %H:%M:%S GMT", gmtime_r(&t, &tm));
}

static void log_request(const struct client *c, const struct request *r, int status, long long n)
{
    if (!verbose)
        return;
    fprintf(stderr, "%s \"%s ", c->name, r->method);
    for (const char *p = r->path; *p != '\0'; p++)
        if ((unsigned char) *p < ' ' || *p == '"' || *p == '\\' || (unsigned char) *p >= 127)
            fprintf(stderr, "\\x%02x", (unsigned char) *p);
        else
            fputc(*p, stderr);
    fprintf(stderr, "\" %d %lld\n", status, n);
}

/* Status line and headers; length is that of the body, or -1 if there can be none (304);
   extra are more header lines, or "" */
static int send_head(struct client *c, const struct request *r, int status, const char *type, long long length,
                     const char *extra)
{
    char *head, date[64], size[48] = "";
    int n, err;

    http_date(date, sizeof(date), time(NULL));
    if (length >= 0)
        snprintf(size, sizeof(size), "Content-Length: %lld\r\n", length);
    n = asprintf(&head, "HTTP/1.1 %d %s\r\nDate: %s\r\nServer: butos\r\nConnection: %s\r\n%s%s%s"
                        "%s%s\r\n", status, reason(status), date,
                 r->keep ? "keep-alive" : "close", type ? "Content-Type: " : "", type ? type : "",
                 type ? "\r\n" : "", extra, size);
    if (n < 0)
        return -1;
    log_request(c, r, status, length < 0 ? 0 : length);
    err = send_all(c->fd, head, (size_t) n);
    free(head);
    return err;
}

/* A whole answer with a small page */
static int send_page(struct client *c, const struct request *r, int status, const char *extra, const char *html)
{
    if (send_head(c, r, status, "text/html; charset=utf-8", (long long) strlen(html), extra) < 0)
        return -1;
    return r->head ? 0 : send_all(c->fd, html, strlen(html));
}

static int send_error(struct client *c, const struct request *r, int status, const char *extra)
{
    char html[256];

    snprintf(html, sizeof(html), "<!DOCTYPE html>\n<title>%d %s</title>\n<h1>%d %s</h1>\n", status,
             reason(status), status, reason(status));
    return send_page(c, r, status, extra, html);
}

/* ---- text of the pages ---- */

static void put_html(FILE *f, const char *s)
{
    for (; *s != '\0'; s++)
        switch (*s) {
        case '<': fputs("&lt;", f); break;
        case '>': fputs("&gt;", f); break;
        case '&': fputs("&amp;", f); break;
        case '"': fputs("&quot;", f); break;
        case '\'': fputs("&#39;", f); break;
        default: fputc(*s, f);
        }
}

static void put_url(FILE *f, const char *s)
{
    for (; *s != '\0'; s++)
        if (isalnum((unsigned char) *s) || strchr("/-_.~", *s) != NULL)
            fputc(*s, f);
        else
            fprintf(f, "%%%02X", (unsigned char) *s);
}

static const char *mime_type(const char *path)
{
    static const char *const types[][2] = {
        { "html", "text/html; charset=utf-8" }, { "htm", "text/html; charset=utf-8" },
        { "css", "text/css; charset=utf-8" }, { "js", "text/javascript; charset=utf-8" },
        { "txt", "text/plain; charset=utf-8" }, { "md", "text/plain; charset=utf-8" },
        { "c", "text/plain; charset=utf-8" }, { "h", "text/plain; charset=utf-8" },
        { "sh", "text/plain; charset=utf-8" }, { "json", "application/json" }, { "xml", "application/xml" },
        { "svg", "image/svg+xml" }, { "png", "image/png" }, { "jpg", "image/jpeg" }, { "jpeg", "image/jpeg" },
        { "gif", "image/gif" }, { "ico", "image/x-icon" }, { "pdf", "application/pdf" },
    };
    const char *dot = strrchr(path, '.');

    if (dot != NULL)
        for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++)
            if (strcasecmp(dot + 1, types[i][0]) == 0)
                return types[i][1];
    return "application/octet-stream";
}

/* ---- files ---- */

static int send_list(struct client *c, const struct request *r, const char *dir)
{
    struct dirent **list;
    int n = scandir(dir, &list, NULL, alphasort), result;
    char *html = NULL;
    size_t size;
    FILE *f;

    if (n < 0)
        return send_error(c, r, 403, "");
    f = open_memstream(&html, &size);
    if (f == NULL)
        return -1;
    fputs("<!DOCTYPE html>\n<title>", f);
    put_html(f, r->path);
    fputs("</title>\n<h1>", f);
    put_html(f, r->path);
    fputs("</h1>\n<table>\n", f);
    for (int i = 0; i < n; i++) {
        const char *name = list[i]->d_name;
        char path[PATH_MAX];
        struct stat st;

        if (strcmp(name, ".") != 0 && (strcmp(name, "..") != 0 || strcmp(r->path, "/") != 0) &&
            snprintf(path, sizeof(path), "%s/%s", dir, name) < (int) sizeof(path) && stat(path, &st) == 0) {
            int is_dir = S_ISDIR(st.st_mode);

            /* "./": a name with a colon isn't a scheme */
            fputs("<tr><td><a href=\"./", f);
            put_url(f, name);
            fputs(is_dir ? "/\">" : "\">", f);
            put_html(f, name);
            fputs(is_dir ? "/</a><td>" : "</a><td>", f);
            if (!is_dir)
                fprintf(f, "%lld", (long long) st.st_size);
            fputc('\n', f);
        }
        free(list[i]);
    }
    free(list);
    fputs("</table>\n", f);
    if (fclose(f) != 0)
        return -1;
    result = send_page(c, r, 200, "", html);
    free(html);
    return result;
}

/* "bytes=a-b", "bytes=a-" or "bytes=-n": 1 with the range, 0 to send everything, -1 if there
   is nothing there */
static int parse_range(const char *s, long long size, long long *from, long long *to)
{
    char *end;

    if (strncmp(s, "bytes=", 6) != 0 || strchr(s, ',') != NULL)
        return 0;
    s += 6;
    if (*s == '-') {
        if (!isdigit((unsigned char) s[1]))
            return 0;
        *from = strtoll(s + 1, &end, 10);
        if (*end != '\0')
            return 0;
        if (*from == 0 || size == 0)
            return -1;
        *from = *from < size ? size - *from : 0;
        *to = size - 1;
        return 1;
    }
    if (!isdigit((unsigned char) *s))
        return 0;
    *from = strtoll(s, &end, 10);
    if (*end++ != '-')
        return 0;
    *to = size - 1;
    if (*end != '\0') {
        long long last;

        if (!isdigit((unsigned char) *end))
            return 0;
        last = strtoll(end, &end, 10);
        if (*end != '\0' || last < *from)
            return 0;
        if (last < *to)
            *to = last;
    }
    return *from < size ? 1 : -1;
}

static int send_file(struct client *c, const struct request *r, const char *path)
{
    static char buf[65536];
    char extra[256], date[64];
    long long from = 0, to, left;
    int fd, partial = 0;
    struct stat st;
    struct tm tm;
    char *end;

    /* Only regular files: the others could block, or have no end */
    if (stat(path, &st) < 0)
        return send_error(c, r, errno == ENOENT || errno == ENOTDIR || errno == ENAMETOOLONG ? 404 : 403, "");
    fd = S_ISREG(st.st_mode) ? open(path, O_RDONLY | O_NONBLOCK) : -1;
    if (fd < 0 || fstat(fd, &st) < 0 || !S_ISREG(st.st_mode)) {
        if (fd >= 0)
            close(fd);
        return send_error(c, r, 403, "");
    }
    /* Never later than the date of the answer: the disk may have been written in another time zone */
    http_date(date, sizeof(date), st.st_mtime < time(NULL) ? st.st_mtime : time(NULL));
    snprintf(extra, sizeof(extra), "Last-Modified: %s\r\nAccept-Ranges: bytes\r\n", date);
    memset(&tm, 0, sizeof(tm));
    if (r->since[0] != '\0' && (end = strptime(r->since, "%a, %d %b %Y %H:%M:%S GMT", &tm)) != NULL &&
        *end == '\0' && st.st_mtime <= timegm(&tm)) {
        close(fd);
        return send_head(c, r, 304, NULL, -1, extra);
    }
    to = st.st_size - 1;
    if (r->range[0] != '\0')
        partial = parse_range(r->range, st.st_size, &from, &to);
    if (partial < 0) {
        close(fd);
        snprintf(extra, sizeof(extra), "Content-Range: bytes */%lld\r\n", (long long) st.st_size);
        return send_error(c, r, 416, extra);
    }
    if (partial)
        snprintf(extra + strlen(extra), sizeof(extra) - strlen(extra), "Content-Range: bytes %lld-%lld/%lld\r\n",
                 from, to, (long long) st.st_size);
    left = to - from + 1;
    if (send_head(c, r, partial ? 206 : 200, mime_type(path), left, extra) < 0 ||
        (from > 0 && lseek(fd, (off_t) from, SEEK_SET) < 0)) {
        close(fd);
        return -1;
    }
    while (!r->head && left > 0) {
        ssize_t n = read(fd, buf, left < (long long) sizeof(buf) ? (size_t) left : sizeof(buf));

        /* A file that got shorter: only closing the connection tells */
        if (n <= 0 || send_all(c->fd, buf, (size_t) n) < 0) {
            close(fd);
            return -1;
        }
        left -= n;
    }
    close(fd);
    return 0;
}

static int answer(struct client *c, const struct request *r)
{
    char path[PATH_MAX], *extra = NULL;
    size_t len, size;
    struct stat st;
    int result;
    FILE *f;

    if (snprintf(path, sizeof(path), "%s%s", root, r->path) >= (int) sizeof(path) - 12)
        return send_error(c, r, 414, "");
    if (stat(path, &st) < 0 || !S_ISDIR(st.st_mode))
        return send_file(c, r, path);
    len = strlen(path);
    if (path[len - 1] != '/') {
        /* Relative links in the page need the final slash */
        f = open_memstream(&extra, &size);
        if (f == NULL)
            return -1;
        fputs("Location: ", f);
        put_url(f, r->path);
        fputs("/\r\n", f);
        if (fclose(f) != 0)
            return -1;
        result = send_error(c, r, 301, extra);
        free(extra);
        return result;
    }
    strcpy(path + len, "index.html");
    if (stat(path, &st) == 0)
        return send_file(c, r, path);
    path[len] = '\0';
    return send_list(c, r, path);
}

/* ---- requests ---- */

static int hex(int c)
{
    return isdigit(c) ? c - '0' : isxdigit(c) ? tolower(c) - 'a' + 10 : -1;
}

/* The path of a request target in out (LINE_SIZE bytes, as long as the line it comes from):
   0, or -1 if it's invalid or leaves the directory */
static int decode_path(const char *s, char *out)
{
    char *o = out;

    if (strncasecmp(s, "http://", 7) == 0) {
        s += 7;
        s += strcspn(s, "/?");
        if (*s != '/')
            s = "/";
    }
    if (*s != '/')
        return -1;
    while (*s != '\0' && *s != '?' && *s != '#') {
        int c = (unsigned char) *s++;

        if (c == '%') {
            int h = hex((unsigned char) s[0]), l = h < 0 ? -1 : hex((unsigned char) s[1]);

            if (l < 0 || (h | l) == 0)
                return -1;
            c = h << 4 | l;
            s += 2;
        }
        if (c == '/' && o > out && o[-1] == '/')
            continue;           /* also keeps "//host" out of the redirections */
        *o++ = (char) c;
    }
    *o = '\0';
    for (const char *p = out; (p = strstr(p, "/..")) != NULL; p += 3)
        if (p[3] == '/' || p[3] == '\0')
            return -1;
    return 0;
}

/* Reads a line without its end: 0, -1 if there is none, -2 if it's too long */
static int get_line(FILE *in, char *line)
{
    size_t n;

    if (fgets(line, LINE_SIZE, in) == NULL)
        return -1;
    n = strlen(line);
    if (n == 0 || line[n - 1] != '\n')
        return n == LINE_SIZE - 1 ? -2 : -1;
    line[--n] = '\0';
    if (n > 0 && line[n - 1] == '\r')
        line[n - 1] = '\0';
    return 0;
}

/* Next request: 0, the status of an error to report, or -1 at the end of the connection */
static int read_request(FILE *in, struct request *r)
{
    static char line[LINE_SIZE];
    char *target, *version, *value;
    int e, minor, n = 0;

    memset(r, 0, sizeof(*r));
    e = get_line(in, line);
    if (e == 0 && *line == '\0')
        e = get_line(in, line);     /* some clients send an empty line after a body */
    if (e < 0)
        return e == -2 ? 414 : -1;
    target = strchr(line, ' ');
    version = target != NULL ? strchr(target + 1, ' ') : NULL;
    if (version == NULL || target - line >= (long) sizeof(r->method))
        return 400;
    *target++ = '\0';
    *version++ = '\0';
    strcpy(r->method, line);
    r->head = strcmp(line, "HEAD") == 0;
    if (strncmp(version, "HTTP/", 5) != 0)
        return 400;
    if (strncmp(version, "HTTP/1.", 7) != 0)
        return 505;
    minor = atoi(version + 7);
    if (decode_path(target, r->path) < 0) {
        r->path[0] = '\0';
        return 400;
    }
    r->keep = minor >= 1;
    for (;;) {
        e = get_line(in, line);
        if (e == -1)
            return -1;
        if (e == -2 || ++n > HEADERS_MAX) {
            r->keep = 0;
            return 431;
        }
        if (*line == '\0')
            break;
        value = strchr(line, ':');
        if (value == NULL) {
            r->keep = 0;
            return 400;
        }
        *value++ = '\0';
        value += strspn(value, " \t");
        if (strcasecmp(line, "Connection") == 0) {
            if (strcasestr(value, "close") != NULL)
                r->keep = 0;
            else if (strcasestr(value, "keep-alive") != NULL)
                r->keep = 1;
        } else if (strcasecmp(line, "Transfer-Encoding") == 0 ||
                   (strcasecmp(line, "Content-Length") == 0 && strcmp(value, "0") != 0)) {
            r->has_body = 1;
        } else if (strcasecmp(line, "Range") == 0 && strlen(value) < sizeof(r->range)) {
            strcpy(r->range, value);
        } else if (strcasecmp(line, "If-Modified-Since") == 0 && strlen(value) < sizeof(r->since)) {
            strcpy(r->since, value);
        }
    }
    /* A body is never read, so what follows it can't be told from it */
    if (r->has_body)
        r->keep = 0;
    return strcmp(r->method, "GET") == 0 || r->head ? 0 : 405;
}

static void serve(struct client *c)
{
    static struct request r;
    FILE *in = fdopen(c->fd, "r");
    char junk[4096];
    int on = 1, e;

    if (in == NULL)
        return;
    set_timeout(c->fd, SEND_SECS);
    setsockopt(c->fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    do {
        /* The default action ends this process: slow clients can't keep it forever */
        alarm(REQUEST_SECS);
        e = read_request(in, &r);
        alarm(0);
        if (e < 0)
            return;
        if (e > 0) {
            if (e != 405)
                r.keep = 0;
            e = send_error(c, &r, e, e == 405 ? "Allow: GET, HEAD\r\n" : "");
        } else {
            e = answer(c, &r);
        }
    } while (e == 0 && r.keep);
    if (e < 0)
        return;
    /* Closing with something unread would reset the connection, and the answer could get lost */
    shutdown(c->fd, SHUT_WR);
    alarm(5);
    while (recv(c->fd, junk, sizeof(junk), 0) > 0)
        ;
}

static void on_child(int sig)
{
    (void) sig;                 /* only to interrupt accept */
}

int main(int argc, char **argv)
{
    int c, foreground = 0, clients = 0, on = 1, l;
    const char *host = NULL, *port = "80";
    struct addrinfo hints, *ai;
    struct sigaction sa;

    while ((c = getopt(argc, argv, "a:fp:v")) != -1) {
        switch (c) {
        case 'a': host = optarg; break;
        case 'f': foreground = 1; break;
        case 'p': port = optarg; break;
        case 'v': verbose = 1; break;
        default: goto usage;
        }
    }
    if (argc - optind > 1)
        goto usage;
    if (realpath(optind < argc ? argv[optind] : "/var/www", root) == NULL)
        err(1, "%s", optind < argc ? argv[optind] : "/var/www");
    if (strcmp(root, "/") == 0)
        root[0] = '\0';

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;
    c = getaddrinfo(host, port, &hints, &ai);
    if (c)
        errx(1, "%s: %s", host != NULL ? host : port, gai_strerror(c));
    l = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (l < 0)
        err(1, "socket");
    setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    if (bind(l, ai->ai_addr, ai->ai_addrlen) < 0 || listen(l, 32) < 0)
        err(1, "port %s", port);
    freeaddrinfo(ai);
    /* The port was all root was needed for */
    if (geteuid() == 0) {
        struct passwd *pw = getpwnam("www");

        if (pw == NULL)
            errx(1, "there is no user www");
        if (initgroups(pw->pw_name, pw->pw_gid) < 0 || setgid(pw->pw_gid) < 0 || setuid(pw->pw_uid) < 0)
            err(1, "can't become www");
    }
    if (!foreground && daemon(0, 0) < 0)
        err(1, "daemon");
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_child;
    sigaction(SIGCHLD, &sa, NULL);

    for (;;) {
        struct client cl;
        struct sockaddr_in peer;
        socklen_t len = sizeof(peer);
        pid_t pid;

        while (clients > 0 && waitpid(-1, NULL, clients < CLIENTS_MAX ? WNOHANG : 0) > 0)
            clients--;
        if (clients >= CLIENTS_MAX)
            continue;
        cl.fd = accept(l, (struct sockaddr *) &peer, &len);
        if (cl.fd < 0) {
            if (errno != EINTR && errno != ECONNABORTED)
                sleep(1);       /* out of memory or descriptors: it may pass */
            continue;
        }
        inet_ntop(AF_INET, &peer.sin_addr, cl.name, sizeof(cl.name));
        pid = fork();
        if (pid == 0) {
            signal(SIGCHLD, SIG_DFL);
            close(l);
            serve(&cl);
            _exit(0);
        }
        if (pid > 0)
            clients++;
        close(cl.fd);
    }
usage:
    fprintf(stderr, "Usage: httpd [-fv] [-a address] [-p port] [directory]\n");
    return 2;
}
