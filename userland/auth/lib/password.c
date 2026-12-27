#include <ctype.h>
#include <crypt.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <shadow.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include "auth.h"

/* The hash of the account; "*" (locked) if it can't be known */
static const char *hash_of(const struct passwd *pw)
{
    struct spwd *sp;

    /* The only place for hashes is /etc/shadow */
    if (strcmp(pw->pw_passwd, "x"))
        return "*";
    sp = getspnam(pw->pw_name);
    return sp ? sp->sp_pwdp : "*";
}

int auth_state(const struct passwd *pw)
{
    const char *h = hash_of(pw);

    return !*h ? AUTH_NONE : *h == '$' ? AUTH_SET : AUTH_LOCKED;
}

static int same(const char *a, const char *b)
{
    size_t la = strlen(a), i;
    unsigned char d = la != strlen(b);

    for (i = 0; !d && i < la; i++)
        d |= (unsigned char) (a[i] ^ b[i]);
    return !d;
}

int auth_check(const struct passwd *pw, const char *password)
{
    const char *h = pw ? hash_of(pw) : "*";
    int known = *h == '$', ok;

    if (!known)
        h = "$6$................$";
    ok = same(crypt(password, h), h);
    return known && ok;
}

const char *auth_hash(const char *password)
{
    static const char chars[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    unsigned char rnd[16];
    char setting[24] = "$6$";
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC), i;

    if (fd < 0 || read(fd, rnd, sizeof rnd) != sizeof rnd)
        err(1, "/dev/urandom");
    close(fd);
    for (i = 0; i < 16; i++)
        setting[3 + i] = chars[rnd[i] & 63];
    strcpy(setting + 19, "$");
    return crypt(password, setting);
}

/* One byte within the deadline: 1, or 0 */
static int next_byte(int fd, char *c, time_t deadline)
{
    for (;;) {
        struct timespec now;
        struct pollfd p = { fd, POLLIN, 0 };
        long left = -1;
        int r;

        if (deadline) {
            clock_gettime(CLOCK_MONOTONIC, &now);
            if (now.tv_sec >= deadline)
                return 0;
            left = (long) (deadline - now.tv_sec) * 1000;
        }
        r = poll(&p, 1, (int) left);
        if (r < 0 && errno != EINTR)
            return 0;
        if (r <= 0)
            continue;
        r = (int) read(fd, c, 1);
        if (r < 0 && errno == EINTR)
            continue;
        return r == 1;
    }
}

const char *auth_read_password(const char *prompt, int use_stdin, unsigned timeout)
{
    static char buf[PASSWORD_MAX];
    struct termios old, raw;
    struct timespec now;
    time_t deadline = 0;
    size_t n = 0;
    int fd = -1, done = 0, ok = 0;
    char c;

    if (timeout) {
        clock_gettime(CLOCK_MONOTONIC, &now);
        deadline = now.tv_sec + (time_t) timeout;
    }
    if (use_stdin != 1) {
        fd = open("/dev/tty", O_RDWR | O_CLOEXEC);
        if (fd < 0 && isatty(0))
            fd = 0;
        if (fd < 0 && !use_stdin) {
            warnx("a terminal is required to read the password");
            return NULL;
        }
    }
    if (fd < 0) {
        while (n < sizeof buf - 1 && next_byte(0, &c, deadline)) {
            ok = 1;
            if (c == '\n')
                break;
            buf[n++] = c;
        }
        buf[n] = 0;
        return ok ? buf : NULL;
    }

    if (tcgetattr(fd, &old) < 0)
        return NULL;
    /* Keys are handled here, so that no signal can leave the echo off */
    raw = old;
    raw.c_lflag &= ~(tcflag_t) (ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    raw.c_iflag |= ICRNL;
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(fd, TCSAFLUSH, &raw);
    (void) !write(fd ? fd : 1, prompt, strlen(prompt));
    while (!done && next_byte(fd, &c, deadline)) {
        if (c == '\n')
            done = ok = 1;
        else if (c == 3 || c == 28 || (c == 4 && n == 0))
            done = 1;
        else if (c == 0x7f || c == '\b') {
            /* A whole UTF-8 character */
            while (n > 0 && (buf[--n] & 0xc0) == 0x80)
                ;
        } else if (c == 21)
            n = 0;
        else if (c && n < sizeof buf - 1)
            buf[n++] = c;
    }
    tcsetattr(fd, TCSAFLUSH, &old);
    (void) !write(fd ? fd : 1, "\n", 1);
    if (fd)
        close(fd);
    buf[n] = 0;
    if (!ok)
        explicit_bzero(buf, sizeof buf);
    return ok ? buf : NULL;
}

/* What is wrong with a new password, NULL if nothing */
static const char *weakness(const char *name, const char *old, const char *new)
{
    size_t l = strlen(new), i;
    int kinds[4] = { 0 };

    if (l < 6)
        return "it is too short (less than 6 characters)";
    if (old && !strcmp(old, new))
        return "it is the same as the old one";
    if (strcasestr(new, name))
        return "it contains the user name";
    for (i = 0; i < l; i++) {
        unsigned char c = (unsigned char) new[i];

        kinds[isdigit(c) ? 0 : islower(c) ? 1 : isupper(c) ? 2 : 3] = 1;
    }
    if (l < 8 && kinds[0] + kinds[1] + kinds[2] + kinds[3] < 2)
        return "it is too simple";
    return NULL;
}

const char *auth_new_password(const char *name, const char *old, int by_root)
{
    static char first[PASSWORD_MAX];
    int tries;

    for (tries = 0; tries < 3; tries++) {
        const char *p = auth_read_password("New password: ", 2, 0), *why;

        if (!p)
            return NULL;
        strcpy(first, p);
        if (!*first) {
            fprintf(stderr, "No password given.\n");
            continue;
        }
        why = weakness(name, old, first);
        if (why) {
            fprintf(stderr, "%s password: %s\n", by_root ? "Weak" : "Bad", why);
            if (!by_root)
                continue;
        }
        p = auth_read_password("Retype the new password: ", 2, 0);
        if (!p)
            break;
        if (!strcmp(first, p))
            return first;
        fprintf(stderr, "The passwords don't match.\n");
    }
    explicit_bzero(first, sizeof first);
    return NULL;
}
