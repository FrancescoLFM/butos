/*
 * wget - fetch files with HTTP and HTTPS
 *
 *   wget [-qS] [-O file] [-T seconds] [--ca-certificate=file]
 *        [--no-check-certificate] url ...
 *
 *   -O  write everything to this file (- is the standard output)
 *   -S  show the headers of the answers
 *   -T  limit for connecting and for waiting for data (default 60)
 *   --ca-certificate        authorities to trust (default /etc/ssl/cert.pem)
 *   --no-check-certificate  accept any certificate: whoever is in between can
 *                           read and change everything
 *
 * Exit status as GNU wget: 1 generic, 3 file, 4 network, 5 TLS, 7 protocol,
 * 8 error reported by the server.
 */
#include <ctype.h>
#include <fcntl.h>
#include <getopt.h>
#include <signal.h>
#include <time.h>
#include "conn.h"
#include "netutil.h"

#define URL_SIZE        2048
#define LINE_SIZE       8192
#define HEADERS_MAX     200
#define REDIRECTS_MAX   10

enum { E_GENERIC = 1, E_FILE = 3, E_NETWORK = 4, E_TLS = 5, E_PROTOCOL = 7, E_SERVER = 8 };

struct url {
    int https;
    char host[256];
    char port[8];
    char path[URL_SIZE];        /* with the query, escaped */
};

static int quiet, show_headers, secs = 60;

/* Text from the network is shown without the characters that could drive the terminal */
static char *clean(char *s)
{
    for (char *p = s; *p != '\0'; p++)
        if ((unsigned char) *p < ' ' || (unsigned char) *p >= 127)
            *p = '?';
    return s;
}

static long now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Appends what goes in a request line, escaping what can't be there: -1 if too long */
static int put_path(char *out, const char *s, size_t n)
{
    size_t len = strlen(out);

    for (; n > 0 && *s != '\0' && *s != '#'; s++, n--) {
        unsigned char c = (unsigned char) *s;

        if (len + 4 > URL_SIZE)
            return -1;
        if (c <= ' ' || c >= 127 || c == '"' || c == '<' || c == '>')
            len += (size_t) sprintf(out + len, "%%%02X", c);
        else
            out[len++] = (char) c;
        out[len] = '\0';
    }
    return 0;
}

/* Resolves the "." and ".." components of a path, as RFC 3986 5.2.4: servers refuse them */
static void remove_dots(char *path)
{
    char *in = path, *out = path, *end = path + strcspn(path, "?");

    while (in < end) {
        size_t n = 1 + strcspn(in + 1, "/?");       /* the slash and the component */

        if (n == 2 && in[1] == '.') {
            if (in + n == end)
                *out++ = '/';
        } else if (n == 3 && in[1] == '.' && in[2] == '.') {
            while (out > path && *--out != '/')
                ;
            if (in + n == end)
                *out++ = '/';
        } else {
            memmove(out, in, n);
            out += n;
        }
        in += n;
    }
    memmove(out, end, strlen(end) + 1);
}

static const char *default_port(const struct url *u)
{
    return u->https ? "443" : "80";
}

/* Parses "[http[s]://]host[:port][/path]": NULL or what is wrong */
static const char *parse_url(const char *s, struct url *u)
{
    const char *sep = strstr(s, "://"), *end, *colon;
    size_t n;

    if (sep != NULL && strcspn(s, "/?#") >= (size_t) (sep - s)) {
        u->https = sep - s == 5 && strncasecmp(s, "https", 5) == 0;
        if (!u->https && (sep - s != 4 || strncasecmp(s, "http", 4) != 0))
            return "only http and https are supported";
        s = sep + 3;
    } else {
        u->https = 0;
    }
    end = s + strcspn(s, "/?#");
    if (memchr(s, '@', (size_t) (end - s)) != NULL)
        return "user names are not supported";
    colon = memchr(s, ':', (size_t) (end - s));
    n = (size_t) ((colon != NULL ? colon : end) - s);
    if (n == 0 || n >= sizeof(u->host))
        return "invalid host";
    memcpy(u->host, s, n);
    u->host[n] = '\0';
    if (strspn(u->host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_") != n)
        return "invalid host";
    strcpy(u->port, default_port(u));
    if (colon != NULL && colon + 1 < end) {
        n = (size_t) (end - colon - 1);
        if (n > 5 || strspn(colon + 1, "0123456789") < n)
            return "invalid port";
        memcpy(u->port, colon + 1, n);
        u->port[n] = '\0';
    }
    strcpy(u->path, *end == '/' ? "" : "/");
    if (put_path(u->path, end, strlen(end)) < 0)
        return "URL too long";
    remove_dots(u->path);
    return NULL;
}

/* Where a redirection from u leads: absolute, or relative to the current page */
static const char *follow(const char *to, struct url *u)
{
    char text[URL_SIZE], *slash;
    size_t scheme = strcspn(to, ":/?#");

    if (to[scheme] == ':')
        return strncmp(to + scheme, "://", 3) == 0 ? parse_url(to, u) : "invalid redirection";
    if (strncmp(to, "//", 2) == 0) {
        if (snprintf(text, sizeof(text), "http%s:%s", u->https ? "s" : "", to) >= (int) sizeof(text))
            return "URL too long";
        return parse_url(text, u);
    }
    if (*to == '/') {
        u->path[0] = '\0';
    } else {
        u->path[strcspn(u->path, "?")] = '\0';
        slash = strrchr(u->path, '/');
        if (*to != '?' && *to != '\0')
            slash[1] = '\0';
    }
    if (put_path(u->path, to, strlen(to)) < 0)
        return "URL too long";
    remove_dots(u->path);
    return NULL;
}

/* Name for the file of a URL: its last component, in the current directory and never over
   something that is already there. The name comes from the command line, not from the server */
static void pick_name(const struct url *u, char *name, size_t size)
{
    char path[URL_SIZE], *base, *out;
    size_t len;

    strcpy(path, u->path);
    path[strcspn(path, "?")] = '\0';
    base = out = strrchr(path, '/') + 1;
    for (char *p = base; *p != '\0'; p++) {
        unsigned v;

        if (*p == '%' && isxdigit((unsigned char) p[1]) && isxdigit((unsigned char) p[2])) {
            sscanf(p + 1, "%2x", &v);
            p += 2;
            *out++ = v < ' ' || v == '/' || v == 127 ? '_' : (char) v;
        } else {
            *out++ = *p;
        }
    }
    *out = '\0';
    if (*base == '\0' || strcmp(base, ".") == 0 || strcmp(base, "..") == 0)
        base = "index.html";
    len = (size_t) snprintf(name, size - 8, "%s", base);
    if (len >= size - 8)
        len = size - 9;
    for (int i = 1; access(name, F_OK) == 0 && i < 1000; i++)
        sprintf(name + len, ".%d", i);
}

struct response {
    int status;
    char reason[64];
    char location[URL_SIZE];
    long long length;           /* -1: until the connection is closed */
    int chunked;
};

static int read_headers(struct conn *in, struct response *r)
{
    static char line[LINE_SIZE];
    char *value, *end;
    int n = 0;

    do {                        /* 1xx answers come before the real one */
        memset(r, 0, sizeof(*r));
        r->length = -1;
        if (conn_line(in, line, sizeof(line)) < 0 || strncmp(line, "HTTP/1.", 7) != 0 || line[7] == '\0' || line[8] != ' ' ||
            !isdigit((unsigned char) line[9]))
            return -1;
        r->status = (int) strtol(line + 9, &end, 10);
        snprintf(r->reason, sizeof(r->reason), "%s", end + strspn(end, " "));
        clean(r->reason);
        if (show_headers)
            fprintf(stderr, "  %s\n", clean(line));
        for (;;) {
            if (conn_line(in, line, sizeof(line)) < 0 || ++n > HEADERS_MAX)
                return -1;
            if (*line == '\0')
                break;
            value = strchr(line, ':');
            if (value == NULL)
                continue;
            *value++ = '\0';
            value += strspn(value, " \t");
            if (strcasecmp(line, "Content-Length") == 0) {
                errno = 0;
                r->length = strtoll(value, &end, 10);
                if (!isdigit((unsigned char) *value) || end[strspn(end, " \t")] != '\0' || errno)
                    return -1;
            } else if (strcasecmp(line, "Transfer-Encoding") == 0) {
                r->chunked = strcasecmp(value, "chunked") == 0;
                if (!r->chunked)
                    return -1;
            } else if (strcasecmp(line, "Location") == 0) {
                if (strlen(value) >= sizeof(r->location))
                    return -1;
                strcpy(r->location, value);
            }
            if (show_headers) {
                fprintf(stderr, "  %s: ", clean(line));
                fprintf(stderr, "%s\n", clean(value));
            }
        }
    } while (r->status >= 100 && r->status < 200);
    return 0;
}

struct progress {
    const char *name;
    long long done, total;
    long start, last;
};

static void show_progress(struct progress *p, int final)
{
    long t = now_ms(), ms = t - p->start + 1;

    if (quiet || (!final && (t - p->last < 250 || !isatty(2))))
        return;
    p->last = t;
    fprintf(stderr, "%s%s  %lld bytes", isatty(2) ? "\r\033[K" : "", p->name, p->done);
    if (!final && p->total > 0)
        fprintf(stderr, "  %d%%", (int) (p->done * 100 / p->total));
    fprintf(stderr, "  %lld KB/s%s", p->done / ms, final ? "\n" : "");
}

/* Copies n bytes (-1: up to the end): 0 or an exit status */
static int copy(struct conn *in, FILE *out, long long n, struct progress *p)
{
    static char buf[32768];

    while (n != 0) {
        size_t want = n < 0 || n > (long long) sizeof(buf) ? sizeof(buf) : (size_t) n;
        size_t got = conn_read(in, buf, want);

        if (got > 0 && fwrite(buf, 1, got, out) != got) {
            warn("%s", p->name);
            return E_FILE;
        }
        p->done += (long long) got;
        if (n > 0)
            n -= (long long) got;
        show_progress(p, 0);
        if (got < want) {
            if (n < 0 && in->error == NULL)
                return 0;
            warnx("%s: %s", p->name, in->error != NULL ? in->error : "the connection was closed before the end");
            return E_NETWORK;
        }
    }
    return 0;
}

static int copy_chunked(struct conn *in, FILE *out, struct progress *p)
{
    static char line[LINE_SIZE];
    int status;

    for (;;) {
        unsigned long long n;
        char *end;

        errno = 0;
        if (conn_line(in, line, sizeof(line)) < 0 || !isxdigit((unsigned char) *line))
            break;
        n = strtoull(line, &end, 16);
        if (errno || n > 0x7FFFFFFFFFFFFFFFull || (*end != '\0' && *end != ';' && *end != ' '))
            break;
        if (n == 0)
            return 0;           /* what follows isn't interesting */
        status = copy(in, out, (long long) n, p);
        if (status)
            return status;
        if (conn_line(in, line, sizeof(line)) < 0 || *line != '\0')
            break;
    }
    warnx("%s: %s", p->name, in->error != NULL ? in->error : "malformed or incomplete data");
    return E_NETWORK;
}

static int send_request(struct conn *c, const struct url *u)
{
    static char text[URL_SIZE + 512];
    int other_port = strcmp(u->port, default_port(u)) != 0;
    int n = snprintf(text, sizeof(text), "GET %s HTTP/1.1\r\nHost: %s%s%s\r\nUser-Agent: Wget (butos)\r\n"
                     "Accept: */*\r\nConnection: close\r\n\r\n", u->path, u->host, other_port ? ":" : "",
                     other_port ? u->port : "");

    return conn_write(c, text, (size_t) n);
}

/* One URL into out, or into a new file if it's NULL: 0 or an exit status */
static int fetch(const char *text, FILE *out, const char *out_name)
{
    struct url u, first;
    struct response r;
    struct progress p;
    const char *why = parse_url(text, &u);
    char name[256];
    static struct conn conn, *in = &conn;
    FILE *f;
    int fd, status;

    if (why != NULL) {
        warnx("%s: %s", text, why);
        return E_GENERIC;
    }
    first = u;
    for (int hops = 0;; hops++) {
        status = conn_open(in, u.host, u.port, u.https, secs, &why);
        if (status != CONN_OK) {
            warnx("%s port %s: %s", u.host, u.port, why);
            return status == CONN_TLS ? E_TLS : E_NETWORK;
        }
        /* A server that refuses the request may answer before reading it all */
        send_request(in, &u);
        in->error = NULL;
        if (read_headers(in, &r) < 0) {
            warnx("%s: %s", u.host, in->error != NULL ? in->error : "invalid answer");
            status = in->error != NULL ? E_NETWORK : E_PROTOCOL;
            conn_close(in);
            return status;
        }
        if (r.status < 300 || r.status > 308 || r.status == 304 || r.location[0] == '\0')
            break;
        conn_close(in);
        why = hops >= REDIRECTS_MAX ? "too many redirections" : follow(r.location, &u);
        if (why != NULL) {
            warnx("%s: %s", clean(r.location), why);
            return E_PROTOCOL;
        }
        if (!quiet)
            fprintf(stderr, "redirected to http%s://%s:%s%s\n", u.https ? "s" : "", u.host, u.port, u.path);
    }
    if (r.status < 200 || r.status > 299) {
        warnx("%s: %d %s", text, r.status, r.reason);
        conn_close(in);
        return E_SERVER;
    }

    f = out;
    if (out == NULL) {
        pick_name(&first, name, sizeof(name));
        /* Never through something that appeared in the meantime */
        fd = open(name, O_WRONLY | O_CREAT | O_EXCL, 0644);
        f = fd >= 0 ? fdopen(fd, "w") : NULL;
        if (f == NULL) {
            warn("%s", name);
            conn_close(in);
            return E_FILE;
        }
        out_name = name;
    }
    memset(&p, 0, sizeof(p));
    p.name = out_name;
    p.total = r.length;
    p.start = now_ms();
    status = r.status == 204 ? 0 : r.chunked ? copy_chunked(in, f, &p) : copy(in, f, r.length, &p);
    if ((out == NULL ? fclose(f) : fflush(f)) != 0 && status == 0) {
        warn("%s", p.name);
        status = E_FILE;
    }
    conn_close(in);
    if (status == 0)
        show_progress(&p, 1);
    return status;
}

int main(int argc, char **argv)
{
    static const struct option options[] = {
        { "ca-certificate", required_argument, NULL, 'c' },
        { "no-check-certificate", no_argument, NULL, 'n' },
        { NULL, 0, NULL, 0 },
    };
    const char *out_name = NULL;
    int c, status = 0;
    FILE *out = NULL;
    char *end;

    while ((c = getopt_long(argc, argv, "qSO:T:", options, NULL)) != -1) {
        switch (c) {
        case 'q': quiet = 1; break;
        case 'S': show_headers = 1; break;
        case 'O': out_name = optarg; break;
        case 'c': ca_file = optarg; break;
        case 'n': check_certificate = 0; break;
        case 'T':
            secs = (int) strtol(optarg, &end, 10);
            if (*optarg != '\0' && *end == '\0' && secs >= 0 && secs <= 86400)
                break;
            /* fall through */
        default:
            goto usage;
        }
    }
    if (optind == argc)
        goto usage;
    signal(SIGPIPE, SIG_IGN);
    if (out_name != NULL) {
        out = strcmp(out_name, "-") == 0 ? stdout : fopen(out_name, "w");
        if (out == NULL)
            err(E_FILE, "%s", out_name);
    }
    for (int i = optind; i < argc; i++) {
        c = fetch(argv[i], out, out_name);
        if (status == 0)
            status = c;
    }
    return status;
usage:
    fprintf(stderr, "Usage: wget [-qS] [-O file] [-T seconds] [--ca-certificate=file]\n"
                    "            [--no-check-certificate] url ...\n");
    return 2;
}
