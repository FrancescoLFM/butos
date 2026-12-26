/*
 * telnetd - login shells over the network (RFC 854)
 *
 *   telnetd [-f] [-a address] [-p port]
 *
 *   -f  stay in the foreground
 *
 * Every connection gets a shell on a pseudo terminal, like the console.
 * There are no passwords here and nothing is encrypted: whoever reaches the
 * port is root, so it's only for a port that is not reachable by others.
 *
 * Options: the server echoes and suppresses go ahead (so clients send every
 * character at once), the client tells its window size (NAWS) and terminal
 * type (TERMINAL-TYPE), and sends all 8 bits (BINARY: without it many clients
 * drop the highest one, and with it the accented letters).
 */
#include <ctype.h>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pty.h>
#include <pwd.h>
#include <signal.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include "netutil.h"

#define CLIENTS_MAX     16
#define TERM_WAIT_MS    1000    /* for the client to tell its terminal type */
#define NET_READ        512
#define PTY_READ        4096

/* Commands */
enum { T_EOF = 236, T_SE = 240, T_BRK = 243, T_IP = 244, T_AYT = 246, T_EC = 247, T_EL = 248,
       T_SB = 250, T_WILL = 251, T_WONT = 252, T_DO = 253, T_DONT = 254, T_IAC = 255 };
/* Options */
enum { OPT_BINARY = 0, OPT_ECHO = 1, OPT_SGA = 3, OPT_TTYPE = 24, OPT_NAWS = 31 };

struct buffer {
    unsigned char data[32768];
    size_t off, len;
};

static int net = -1, master = -1;
static struct buffer to_net, to_pty;
static struct winsize window = { 24, 80, 0, 0 };
static char term[32] = "";      /* "" until the client tells it */
static int no_term;             /* it won't */

static long now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Callers check that there is room */
static void put(struct buffer *b, const void *data, size_t n)
{
    if (b->off > 0) {
        memmove(b->data, b->data + b->off, b->len);
        b->off = 0;
    }
    if (n > sizeof(b->data) - b->len)
        n = sizeof(b->data) - b->len;
    memcpy(b->data + b->len, data, n);
    b->len += n;
}

static void put_byte(struct buffer *b, int c)
{
    unsigned char x = (unsigned char) c;

    put(b, &x, 1);
}

static size_t room(const struct buffer *b)
{
    return sizeof(b->data) - b->len;
}

/* Writes what the descriptor takes: 0, or -1 if it's not usable anymore */
static int drain(struct buffer *b, int fd)
{
    ssize_t n = fd == net ? send(fd, b->data + b->off, b->len, MSG_NOSIGNAL) : write(fd, b->data + b->off, b->len);

    if (n < 0)
        return errno == EAGAIN || errno == EINTR ? 0 : -1;
    b->off += (size_t) n;
    b->len -= (size_t) n;
    return 0;
}

/* ---- from the client ---- */

static void command(int cmd, int opt)
{
    unsigned char msg[3] = { T_IAC, (unsigned char) cmd, (unsigned char) opt };

    put(&to_net, msg, sizeof(msg));
}

static void option(int cmd, int opt)
{
    static const unsigned char ask_type[] = { T_IAC, T_SB, OPT_TTYPE, 1, T_IAC, T_SE };
    static int asked, sga;

    switch (cmd) {
    case T_WILL:
        if (opt == OPT_TTYPE && !asked) {
            asked = 1;
            put(&to_net, ask_type, sizeof(ask_type));
        } else if (opt == OPT_SGA && !sga) {
            sga = 1;
            command(T_DO, opt);
        } else if (opt != OPT_NAWS && opt != OPT_TTYPE && opt != OPT_SGA && opt != OPT_BINARY) {
            command(T_DONT, opt);
        }
        break;
    case T_WONT:
        if (opt == OPT_TTYPE)
            no_term = 1;
        break;
    case T_DO:                  /* ECHO and SGA were offered: it's the answer */
        if (opt != OPT_ECHO && opt != OPT_SGA)
            command(T_WONT, opt);
        break;
    }
}

static void suboption(const unsigned char *s, size_t n)
{
    if (n == 5 && s[0] == OPT_NAWS) {
        int cols = s[1] << 8 | s[2], rows = s[3] << 8 | s[4];

        /* Zero means that it doesn't know */
        if (cols > 0)
            window.ws_col = (unsigned short) cols;
        if (rows > 0)
            window.ws_row = (unsigned short) rows;
        if (master >= 0)
            ioctl(master, TIOCSWINSZ, &window);
    } else if (n > 2 && s[0] == OPT_TTYPE && s[1] == 0 && term[0] == '\0') {
        size_t k = 0;

        for (size_t i = 2; i < n && k + 1 < sizeof(term); i++)
            if (isalnum(s[i]) || strchr("-_+.", s[i]) != NULL)
                term[k++] = (char) tolower(s[i]);
        term[k] = '\0';
        no_term = k == 0;
    }
}

/* A command that stands for a key */
static void type_key(int which)
{
    struct termios t;

    if (master >= 0 && tcgetattr(master, &t) == 0 && t.c_cc[which] != 0)
        put_byte(&to_pty, t.c_cc[which]);
}

static void from_client(const unsigned char *in, size_t n)
{
    static enum { DATA, CR, IAC, OPTION, SUB, SUB_IAC } state;
    static unsigned char sub[64];
    static size_t sublen;
    static int cmd;

    for (size_t i = 0; i < n; i++) {
        int c = in[i];

        switch (state) {
        case CR:
            state = DATA;
            if (c == '\n' || c == '\0')
                break;          /* both ways to write a return */
            /* fall through */
        case DATA:
            if (c == T_IAC) {
                state = IAC;
                break;
            }
            put_byte(&to_pty, c);
            if (c == '\r')
                state = CR;
            break;
        case IAC:
            state = DATA;
            switch (c) {
            case T_IAC: put_byte(&to_pty, c); break;
            case T_WILL: case T_WONT: case T_DO: case T_DONT:
                cmd = c;
                state = OPTION;
                break;
            case T_SB:
                sublen = 0;
                state = SUB;
                break;
            case T_IP: case T_BRK: type_key(VINTR); break;
            case T_EC: type_key(VERASE); break;
            case T_EL: type_key(VKILL); break;
            case T_EOF: type_key(VEOF); break;
            case T_AYT: put(&to_net, "\r\n[yes]\r\n", 9); break;
            }
            break;
        case OPTION:
            option(cmd, c);
            state = DATA;
            break;
        case SUB:
            if (c == T_IAC)
                state = SUB_IAC;
            else if (sublen < sizeof(sub))
                sub[sublen++] = (unsigned char) c;
            break;
        case SUB_IAC:
            if (c == T_IAC) {
                if (sublen < sizeof(sub))
                    sub[sublen++] = (unsigned char) c;
                state = SUB;
                break;
            }
            if (c == T_SE)
                suboption(sub, sublen);
            state = DATA;
            break;
        }
    }
}

/* Reads from the client: -1 when it's gone. At most a few bytes of answer for each one read */
static int read_client(void)
{
    unsigned char in[NET_READ];
    ssize_t n = recv(net, in, sizeof(in), 0);

    if (n < 0)
        return errno == EAGAIN || errno == EINTR ? 0 : -1;
    if (n == 0)
        return -1;
    from_client(in, (size_t) n);
    return 0;
}

/* ---- from the terminal ---- */

/* 1 if something was read, 0 if there is nothing, -1 at the end */
static int read_terminal(void)
{
    static int cr;
    unsigned char in[PTY_READ], out[2 * PTY_READ + 1];
    ssize_t n = read(master, in, sizeof(in));
    size_t k = 0;

    if (n < 0)
        return errno == EAGAIN || errno == EINTR ? 0 : -1;
    for (ssize_t i = 0; i < n; i++) {
        /* A return that isn't followed by a newline is followed by a zero */
        if (cr && in[i] != '\n')
            out[k++] = '\0';
        cr = in[i] == '\r';
        if (in[i] == T_IAC)
            out[k++] = T_IAC;
        if (k == sizeof(out) - 1) {
            put(&to_net, out, k);
            k = 0;
        }
        out[k++] = in[i];
    }
    put(&to_net, out, k);
    return n > 0 ? 1 : -1;
}

static void shell(void)
{
    static char home[128], user[64], termvar[48], *env[8];
    struct passwd *pw = getpwuid(0);
    const char *tty = ttyname(0);
    struct utsname un;
    int n = 0;

    signal(SIGPIPE, SIG_DFL);
    signal(SIGCHLD, SIG_DFL);
    snprintf(home, sizeof(home), "HOME=%s", pw != NULL ? pw->pw_dir : "/");
    snprintf(user, sizeof(user), "USER=%s", pw != NULL ? pw->pw_name : "root");
    snprintf(termvar, sizeof(termvar), "TERM=%s", term[0] != '\0' ? term : "vt100");
    env[n++] = home;
    env[n++] = user;
    env[n++] = termvar;
    env[n++] = "SHELL=/bin/sh";
    env[n++] = "PATH=/bin:/usr/bin:/sbin:/usr/sbin";
    env[n] = NULL;
    if (uname(&un) == 0 && tty != NULL)
        printf("%s %s (%s) (%s)\n\n", un.sysname, un.release, un.nodename, tty + strlen("/dev/"));
    fflush(stdout);
    if (chdir(home + strlen("HOME=")) < 0 && chdir("/") < 0)
        _exit(1);
    execle("/bin/sh", "-sh", (char *) NULL, env);
    _exit(127);
}

static void on_child(int sig)
{
    (void) sig;                 /* only to interrupt accept and poll */
}

static void serve(int fd)
{
    long deadline = now_ms() + TERM_WAIT_MS;
    int on = 1, exited = 0, status = 0;
    pid_t pid;

    net = fd;
    fcntl(net, F_SETFL, O_NONBLOCK);
    setsockopt(net, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    setsockopt(net, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on));
    command(T_WILL, OPT_ECHO);
    command(T_WILL, OPT_SGA);
    command(T_DO, OPT_TTYPE);
    command(T_DO, OPT_NAWS);
    command(T_DO, OPT_BINARY);

    /* The shell needs to know the terminal when it starts */
    while (term[0] == '\0' && !no_term) {
        struct pollfd p = { net, (short) (POLLIN | (to_net.len > 0 ? POLLOUT : 0)), 0 };
        long left = deadline - now_ms();

        if (left <= 0 || room(&to_pty) < NET_READ || room(&to_net) < 8 * NET_READ)
            break;
        if (poll(&p, 1, (int) left) <= 0)
            continue;
        if ((p.revents & POLLOUT) && drain(&to_net, net) < 0)
            return;
        if ((p.revents & (POLLIN | POLLHUP | POLLERR)) && read_client() < 0)
            return;
    }
    pid = forkpty(&master, NULL, NULL, &window);
    if (pid < 0) {
        put(&to_net, "telnetd: no terminals left\r\n", 28);
        drain(&to_net, net);
        return;
    }
    if (pid == 0)
        shell();
    fcntl(master, F_SETFL, O_NONBLOCK);
    fcntl(master, F_SETFD, FD_CLOEXEC);

    while (status == 0) {
        int from_net = to_pty.len == 0 && room(&to_net) >= 8 * NET_READ;
        int from_pty = room(&to_net) > 2 * PTY_READ + 1;
        struct pollfd p[2] = {
            { net, (short) ((from_net ? POLLIN : 0) | (to_net.len > 0 ? POLLOUT : 0)), 0 },
            /* Without room for its output not even the hangup is interesting */
            { from_pty || to_pty.len > 0 ? master : -1, (short) ((from_pty ? POLLIN : 0) |
                                                                 (to_pty.len > 0 ? POLLOUT : 0)), 0 },
        };

        /* The timeout is for an exit just before poll. The shell may leave behind
           processes that keep the terminal open: the end is when it exits */
        poll(p, 2, exited && from_pty ? 0 : 1000);
        if (!exited && waitpid(pid, NULL, WNOHANG) == pid) {
            exited = 1;
            continue;
        }
        if ((p[0].revents & POLLOUT) && drain(&to_net, net) < 0)
            break;
        if (from_net && (p[0].revents & (POLLIN | POLLHUP | POLLERR)) && read_client() < 0)
            break;
        if (!from_net && (p[0].revents & (POLLHUP | POLLERR)))
            break;
        if (to_pty.len > 0 && ((p[1].revents & POLLHUP) ||
                               ((p[1].revents & POLLOUT) && drain(&to_pty, master) < 0)))
            to_pty.len = 0;
        if (from_pty && (exited || (p[1].revents & (POLLIN | POLLHUP)))) {
            int r = read_terminal();

            if (r < 0 || (r == 0 && exited))
                status = 1;
        }
    }
    if (status == 1) {
        /* What the shell wrote last */
        fcntl(net, F_SETFL, 0);
        set_timeout(net, 5);
        while (to_net.len > 0 && drain(&to_net, net) == 0)
            ;
        shutdown(net, SHUT_WR);
    }
    /* Hangs up the terminal */
    close(master);
    close(net);
    if (!exited)
        waitpid(pid, NULL, 0);
}

int main(int argc, char **argv)
{
    int c, foreground = 0, clients = 0, on = 1, l;
    const char *host = NULL, *port = "23";
    struct addrinfo hints, *ai;
    struct sigaction sa;

    while ((c = getopt(argc, argv, "a:fp:")) != -1) {
        switch (c) {
        case 'a': host = optarg; break;
        case 'f': foreground = 1; break;
        case 'p': port = optarg; break;
        default: goto usage;
        }
    }
    if (optind != argc)
        goto usage;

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
    if (bind(l, ai->ai_addr, ai->ai_addrlen) < 0 || listen(l, 8) < 0)
        err(1, "port %s", port);
    freeaddrinfo(ai);
    warnx("root shells on port %s, without a password", port);
    if (!foreground && daemon(0, 0) < 0)
        err(1, "daemon");
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_child;
    sigaction(SIGCHLD, &sa, NULL);

    for (;;) {
        pid_t pid;
        int fd;

        while (clients > 0 && waitpid(-1, NULL, clients < CLIENTS_MAX ? WNOHANG : 0) > 0)
            clients--;
        if (clients >= CLIENTS_MAX)
            continue;
        fd = accept4(l, NULL, NULL, SOCK_CLOEXEC);
        if (fd < 0) {
            if (errno != EINTR && errno != ECONNABORTED)
                sleep(1);       /* out of memory or descriptors: it may pass */
            continue;
        }
        pid = fork();
        if (pid == 0) {
            close(l);
            serve(fd);
            _exit(0);
        }
        if (pid > 0)
            clients++;
        close(fd);
    }
usage:
    fprintf(stderr, "Usage: telnetd [-f] [-a address] [-p port]\n");
    return 2;
}
