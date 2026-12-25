/*
 * wget - fetch files with HTTP
 *
 *   wget [-qS] [-O file] [-T seconds] url ...
 *
 *   -O  write everything to this file (- is the standard output)
 *   -S  show the headers of the answers
 *   -T  limit for connecting and for waiting for data (default 60)
 *
 * Only http://: there is no TLS. Exit status as GNU wget: 1 generic, 3 file,
 * 4 network, 7 protocol, 8 error reported by the server.
 */
#include <ctype.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include "netutil.h"

#define URL_SIZE        2048
#define LINE_SIZE       8192
#define HEADERS_MAX     200
#define REDIRECTS_MAX   10

enum { E_GENERIC = 1, E_FILE = 3, E_NETWORK = 4, E_PROTOCOL = 7, E_SERVER = 8 };

struct url {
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

/* Parses "[http://]host[:port][/path]": NULL or what is wrong */
static const char *parse_url(const char *s, struct url *u)
{
    const char *sep = strstr(s, "://"), *end, *colon;
    size_t n;

    if (sep != NULL && strcspn(s, "/?#") >= (size_t) (sep - s)) {
        if (sep - s == 5 && strncasecmp(s, "https", 5) == 0)
            return "https is not supported";
        if (sep - s != 4 || strncasecmp(s, "http", 4) != 0)
            return "only http is supported";
        s = sep + 3;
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
    strcpy(u->port, "80");
    if (colon != NULL && colon + 1 < end) {
        n = (size_t) (end - colon - 1);
        if (n > 5 || strspn(colon + 1, "0123456789") < n)
            return "invalid port";
        memcpy(u->port, colon + 1, n);
        u->port[n] = '\0';
    }
    strcpy(u->path, *end == '/' ? "" : "/");
    return put_path(u->path, end, strlen(end)) < 0 ? "URL too long" : NULL;
}

/* Where a redirection from u leads: absolute, or relative to the current page */
static const char *follow(const char *to, struct url *u)
{
    char text[URL_SIZE], *slash;
    size_t scheme = strcspn(to, ":/?#");

    if (to[scheme] == ':')
        return strncmp(to + scheme, "://", 3) == 0 ? parse_url(to, u) : "invalid redirection";
    if (strncmp(to, "//", 2) == 0) {
        if (snprintf(text, sizeof(text), "http:%s", to) >= (int) sizeof(text))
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
    return put_path(u->path, to, strlen(to)) < 0 ? "URL too long" : NULL;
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

/* A line without its end: -1 at the end of the data, or if it's too long */
static int get_line(FILE *in, char *line)
{
    size_t n;

    if (fgets(line, LINE_SIZE, in) == NULL)
        return -1;
    n = strlen(line);
    if (n == 0 || line[n - 1] != '\n')
        return -1;
    line[--n] = '\0';
    if (n > 0 && line[n - 1] == '\r')
        line[n - 1] = '\0';
    return 0;
}

struct response {
    int status;
    char reason[64];
    char location[URL_SIZE];
    long long length;           /* -1: until the connection is closed */
    int chunked;
};

static int read_headers(FILE *in, struct response *r)
{
    static char line[LINE_SIZE];
    char *value, *end;
    int n = 0;

    do {                        /* 1xx answers come before the real one */
        memset(r, 0, sizeof(*r));
        r->length = -1;
        if (get_line(in, line) < 0 || strncmp(line, "HTTP/1.", 7) != 0 || line[7] == '\0' || line[8] != ' ' ||
            !isdigit((unsigned char) line[9]))
            return -1;
        r->status = (int) strtol(line + 9, &end, 10);
        snprintf(r->reason, sizeof(r->reason), "%s", end + strspn(end, " "));
        clean(r->reason);
        if (show_headers)
            fprintf(stderr, "  %s\n", clean(line));
        for (;;) {
            if (get_line(in, line) < 0 || ++n > HEADERS_MAX)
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
static int copy(FILE *in, FILE *out, long long n, struct progress *p)
{
    static char buf[32768];

    while (n != 0) {
        size_t want = n < 0 || n > (long long) sizeof(buf) ? sizeof(buf) : (size_t) n;
        size_t got = fread(buf, 1, want, in);

        if (got > 0 && fwrite(buf, 1, got, out) != got) {
            warn("%s", p->name);
            return E_FILE;
        }
        p->done += (long long) got;
        if (n > 0)
            n -= (long long) got;
        show_progress(p, 0);
        if (got < want) {
            if (n < 0 && !ferror(in))
                return 0;
            warnx("%s: %s", p->name, ferror(in) ? strerror(errno == EAGAIN ? ETIMEDOUT : errno) :
                                                  "the connection was closed before the end");
            return E_NETWORK;
        }
    }
    return 0;
}

static int copy_chunked(FILE *in, FILE *out, struct progress *p)
{
    static char line[LINE_SIZE];
    int status;

    for (;;) {
        unsigned long long n;
        char *end;

        errno = 0;
        if (get_line(in, line) < 0 || !isxdigit((unsigned char) *line))
            break;
        n = strtoull(line, &end, 16);
        if (errno || n > 0x7FFFFFFFFFFFFFFFull || (*end != '\0' && *end != ';' && *end != ' '))
            break;
        if (n == 0)
            return 0;           /* what follows isn't interesting */
        status = copy(in, out, (long long) n, p);
        if (status)
            return status;
        if (get_line(in, line) < 0 || *line != '\0')
            break;
    }
    warnx("%s: malformed or incomplete data", p->name);
    return E_NETWORK;
}

/* One URL into out, or into a new file if it's NULL: 0 or an exit status */
static int fetch(const char *text, FILE *out, const char *out_name)
{
    struct url u, first;
    struct response r;
    struct progress p;
    const char *why = parse_url(text, &u);
    char name[256];
    FILE *in, *f;
    int fd, status;

    if (why != NULL) {
        warnx("%s: %s", text, why);
        return E_GENERIC;
    }
    first = u;
    for (int hops = 0;; hops++) {
        int other_port = strcmp(u.port, "80") != 0;

        fd = net_connect(u.host, u.port, SOCK_STREAM, secs, &why);
        if (fd < 0) {
            warnx("%s port %s: %s", u.host, u.port, why);
            return E_NETWORK;
        }
        dprintf(fd, "GET %s HTTP/1.1\r\nHost: %s%s%s\r\nUser-Agent: Wget (butos)\r\nAccept: */*\r\n"
                    "Connection: close\r\n\r\n", u.path, u.host, other_port ? ":" : "", other_port ? u.port : "");
        in = fdopen(fd, "r");
        if (in == NULL)
            err(E_GENERIC, NULL);
        errno = 0;
        if (read_headers(in, &r) < 0) {
            warnx("%s: %s", u.host, ferror(in) && errno ? strerror(errno == EAGAIN ? ETIMEDOUT : errno) :
                                                          "invalid answer");
            status = ferror(in) ? E_NETWORK : E_PROTOCOL;
            fclose(in);
            return status;
        }
        if (r.status < 300 || r.status > 308 || r.status == 304 || r.location[0] == '\0')
            break;
        fclose(in);
        why = hops >= REDIRECTS_MAX ? "too many redirections" : follow(r.location, &u);
        if (why != NULL) {
            warnx("%s: %s", clean(r.location), why);
            return E_PROTOCOL;
        }
        if (!quiet)
            fprintf(stderr, "redirected to http://%s:%s%s\n", u.host, u.port, u.path);
    }
    if (r.status < 200 || r.status > 299) {
        warnx("%s: %d %s", text, r.status, r.reason);
        fclose(in);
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
            fclose(in);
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
    fclose(in);
    if (status == 0)
        show_progress(&p, 1);
    return status;
}

int main(int argc, char **argv)
{
    const char *out_name = NULL;
    int c, status = 0;
    FILE *out = NULL;
    char *end;

    while ((c = getopt(argc, argv, "qSO:T:")) != -1) {
        switch (c) {
        case 'q': quiet = 1; break;
        case 'S': show_headers = 1; break;
        case 'O': out_name = optarg; break;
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
    fprintf(stderr, "Usage: wget [-qS] [-O file] [-T seconds] url ...\n");
    return 2;
}
