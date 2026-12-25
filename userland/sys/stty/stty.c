/*
 * stty - show or change terminal settings
 *
 *   stty [-F device] [-a | -g]
 *   stty [-F device] setting...
 *
 * Settings: [-]flag (icanon, echo, isig, icrnl, opost, onlcr, ixon, ...),
 * raw, -raw/cooked, sane, cbreak, -cbreak, cs5..cs8, intr/quit/erase/kill/
 * eof/eol/start/stop/susp/werase/lnext CHAR (^X, ^?, undef), min N, time N,
 * rows N, cols N, size, speed, a speed number, or the output of -g.
 */
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>
#include <sys/ioctl.h>

enum field { FI, FO, FC, FL };

static const struct flag {
    const char *name;
    enum field field;
    tcflag_t bits;
} flags[] = {
    {"parenb", FC, PARENB}, {"parodd", FC, PARODD}, {"hupcl", FC, HUPCL}, {"cstopb", FC, CSTOPB},
    {"cread", FC, CREAD}, {"clocal", FC, CLOCAL}, {"crtscts", FC, CRTSCTS},
    {"ignbrk", FI, IGNBRK}, {"brkint", FI, BRKINT}, {"ignpar", FI, IGNPAR}, {"parmrk", FI, PARMRK},
    {"inpck", FI, INPCK}, {"istrip", FI, ISTRIP}, {"inlcr", FI, INLCR}, {"igncr", FI, IGNCR},
    {"icrnl", FI, ICRNL}, {"ixon", FI, IXON}, {"ixoff", FI, IXOFF}, {"iuclc", FI, IUCLC},
    {"ixany", FI, IXANY}, {"imaxbel", FI, IMAXBEL}, {"iutf8", FI, IUTF8},
    {"opost", FO, OPOST}, {"olcuc", FO, OLCUC}, {"ocrnl", FO, OCRNL}, {"onlcr", FO, ONLCR},
    {"onocr", FO, ONOCR}, {"onlret", FO, ONLRET}, {"ofill", FO, OFILL}, {"ofdel", FO, OFDEL},
    {"isig", FL, ISIG}, {"icanon", FL, ICANON}, {"iexten", FL, IEXTEN}, {"echo", FL, ECHO},
    {"echoe", FL, ECHOE}, {"echok", FL, ECHOK}, {"echonl", FL, ECHONL}, {"noflsh", FL, NOFLSH},
    {"xcase", FL, XCASE}, {"tostop", FL, TOSTOP}, {"echoprt", FL, ECHOPRT}, {"echoctl", FL, ECHOCTL},
    {"echoke", FL, ECHOKE}, {"flusho", FL, FLUSHO},
};
#define NFLAGS (sizeof(flags) / sizeof(flags[0]))

static const struct cchar {
    const char *name;
    int index;
    cc_t sane;
} cchars[] = {
    {"intr", VINTR, 3}, {"quit", VQUIT, 28}, {"erase", VERASE, 127}, {"kill", VKILL, 21},
    {"eof", VEOF, 4}, {"eol", VEOL, 0}, {"start", VSTART, 17}, {"stop", VSTOP, 19},
    {"susp", VSUSP, 26}, {"werase", VWERASE, 23}, {"lnext", VLNEXT, 22},
};
#define NCCHARS (sizeof(cchars) / sizeof(cchars[0]))

static const struct {
    unsigned baud;
    speed_t code;
} speeds[] = {
    {0, B0}, {9600, B9600}, {19200, B19200}, {38400, B38400}, {115200, B115200},
};

static const char *devname = "standard input";

static tcflag_t *field_of(struct termios *t, enum field f)
{
    switch (f) {
    case FI: return &t->c_iflag;
    case FO: return &t->c_oflag;
    case FC: return &t->c_cflag;
    default: return &t->c_lflag;
    }
}

static unsigned baud_of(speed_t s)
{
    for (size_t i = 0; i < sizeof(speeds) / sizeof(speeds[0]); i++)
        if (speeds[i].code == s)
            return speeds[i].baud;
    return 38400;
}

static void usage(void)
{
    fprintf(stderr, "Usage: stty [-F device] [-a | -g | setting...]\n");
    exit(2);
}

static void die(const char *what)
{
    fprintf(stderr, "stty: %s: %s\n", what, strerror(errno));
    exit(1);
}

static const char *cc_str(cc_t c, char *buf)
{
    if (c == 0)
        return "<undef>";
    if (c == 127)
        return "^?";
    if (c < 32) {
        buf[0] = '^';
        buf[1] = (char) (c + '@');
        buf[2] = '\0';
    } else {
        buf[0] = (char) c;
        buf[1] = '\0';
    }
    return buf;
}

static void print_flags(struct termios *t, enum field f, int all)
{
    int first = 1;

    for (size_t i = 0; i < NFLAGS; i++) {
        int on;

        if (flags[i].field != f)
            continue;
        on = (*field_of(t, f) & flags[i].bits) == flags[i].bits;
        if (!all && !on)
            continue;
        printf("%s%s%s", first ? "" : " ", on ? "" : "-", flags[i].name);
        first = 0;
        if (f == FC && strcmp(flags[i].name, "parodd") == 0) {
            static const char *const cs[] = {"cs5", "cs6", "cs7", "cs8"};

            printf(" %s", cs[(t->c_cflag & CSIZE) >> 4]);
        }
    }
    if (!first)
        putchar('\n');
}

static void show(int fd, struct termios *t, int all)
{
    struct winsize ws;
    char buf[4];

    printf("speed %u baud;", baud_of(cfgetospeed(t)));
    if (ioctl(fd, TIOCGWINSZ, &ws) == 0)
        printf(" rows %u; columns %u;", ws.ws_row, ws.ws_col);
    printf(" line = %u;\n", t->c_line);
    if (!all) {
        print_flags(t, FL, 0);
        return;
    }
    for (size_t i = 0; i < NCCHARS; i++)
        printf("%s = %s; ", cchars[i].name, cc_str(t->c_cc[cchars[i].index], buf));
    printf("min = %u; time = %u;\n", t->c_cc[VMIN], t->c_cc[VTIME]);
    print_flags(t, FC, 1);
    print_flags(t, FI, 1);
    print_flags(t, FO, 1);
    print_flags(t, FL, 1);
}

static int parse_cc(const char *s, cc_t *out)
{
    if (strcmp(s, "undef") == 0 || strcmp(s, "^-") == 0) {
        *out = 0;
        return 0;
    }
    if (s[0] == '^' && s[1] != '\0' && s[2] == '\0') {
        *out = s[1] == '?' ? 127 : (cc_t) (toupper((unsigned char) s[1]) & 0x1F);
        return 0;
    }
    if (s[0] != '\0' && s[1] == '\0') {
        *out = (cc_t) s[0];
        return 0;
    }
    if (isdigit((unsigned char) s[0])) {
        *out = (cc_t) strtoul(s, NULL, 0);
        return 0;
    }
    return -1;
}

static void sane(struct termios *t)
{
    t->c_iflag = BRKINT | ICRNL | IXON | IMAXBEL;
    t->c_oflag = OPOST | ONLCR;
    t->c_cflag = (t->c_cflag & ~(CSIZE | PARENB)) | CS8 | CREAD;
    t->c_lflag = ISIG | ICANON | IEXTEN | ECHO | ECHOE | ECHOK | ECHOCTL | ECHOKE;
    for (size_t i = 0; i < NCCHARS; i++)
        t->c_cc[cchars[i].index] = cchars[i].sane;
    t->c_cc[VMIN] = 1;
    t->c_cc[VTIME] = 0;
}

/* -g output: iflag:oflag:cflag:lflag:cc0:...:cc31 */
static int parse_saved(const char *s, struct termios *t)
{
    unsigned long v[4 + NCCS];
    int n = 0;
    char *end;

    while (n < 4 + NCCS) {
        v[n++] = strtoul(s, &end, 16);
        if (end == s)
            return -1;
        s = end;
        if (*s == '\0')
            break;
        if (*s++ != ':')
            return -1;
    }
    if (n != 4 + NCCS || *s != '\0')
        return -1;
    t->c_iflag = (tcflag_t) v[0];
    t->c_oflag = (tcflag_t) v[1];
    t->c_cflag = (tcflag_t) v[2];
    t->c_lflag = (tcflag_t) v[3];
    for (int i = 0; i < NCCS; i++)
        t->c_cc[i] = (cc_t) v[4 + i];
    return 0;
}

int main(int argc, char **argv)
{
    struct termios t;
    struct winsize ws;
    int fd = 0, all = 0, save = 0, i = 1, changed = 0, wschanged = 0;

    for (; i < argc; i++) {
        if (strcmp(argv[i], "-a") == 0 || strcmp(argv[i], "--all") == 0)
            all = 1;
        else if (strcmp(argv[i], "-g") == 0 || strcmp(argv[i], "--save") == 0)
            save = 1;
        else if (strcmp(argv[i], "-F") == 0 && i + 1 < argc) {
            devname = argv[++i];
            fd = open(devname, O_RDWR | O_NONBLOCK);
            if (fd < 0)
                die(devname);
        } else
            break;
    }
    if (tcgetattr(fd, &t) < 0)
        die(devname);
    if (i == argc) {
        if (save) {
            printf("%x:%x:%x:%x", t.c_iflag, t.c_oflag, t.c_cflag, t.c_lflag);
            for (int k = 0; k < NCCS; k++)
                printf(":%x", t.c_cc[k]);
            putchar('\n');
        } else {
            show(fd, &t, all);
        }
        return 0;
    }
    if (all || save)
        usage();
    if (ioctl(fd, TIOCGWINSZ, &ws) < 0)
        memset(&ws, 0, sizeof(ws));
    for (; i < argc; i++) {
        const char *a = argv[i];
        int neg = a[0] == '-';
        const char *name = neg ? a + 1 : a;
        size_t k;

        for (k = 0; k < NFLAGS; k++)
            if (strcmp(flags[k].name, name) == 0) {
                if (neg)
                    *field_of(&t, flags[k].field) &= ~flags[k].bits;
                else
                    *field_of(&t, flags[k].field) |= flags[k].bits;
                changed = 1;
                break;
            }
        if (k < NFLAGS)
            continue;
        for (k = 0; k < NCCHARS; k++)
            if (strcmp(cchars[k].name, a) == 0)
                break;
        if (k < NCCHARS) {
            cc_t c;

            if (i + 1 >= argc || parse_cc(argv[i + 1], &c) < 0) {
                fprintf(stderr, "stty: invalid character for %s\n", a);
                return 1;
            }
            t.c_cc[cchars[k].index] = c;
            changed = 1;
            i++;
            continue;
        }
        if (strcmp(a, "min") == 0 || strcmp(a, "time") == 0) {
            if (i + 1 >= argc)
                usage();
            t.c_cc[a[0] == 'm' ? VMIN : VTIME] = (cc_t) strtoul(argv[++i], NULL, 10);
            changed = 1;
        } else if (strcmp(a, "rows") == 0 || strcmp(a, "cols") == 0 || strcmp(a, "columns") == 0) {
            if (i + 1 >= argc)
                usage();
            if (a[0] == 'r')
                ws.ws_row = (unsigned short) strtoul(argv[++i], NULL, 10);
            else
                ws.ws_col = (unsigned short) strtoul(argv[++i], NULL, 10);
            wschanged = 1;
        } else if (strcmp(a, "size") == 0) {
            printf("%u %u\n", ws.ws_row, ws.ws_col);
        } else if (strcmp(a, "speed") == 0) {
            printf("%u\n", baud_of(cfgetospeed(&t)));
        } else if (strcmp(a, "raw") == 0 || strcmp(a, "-cooked") == 0) {
            t.c_iflag &= ~(tcflag_t) (IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
            t.c_oflag &= ~(tcflag_t) OPOST;
            t.c_lflag &= ~(tcflag_t) (ECHONL | ICANON | ISIG | IEXTEN);
            t.c_cflag = (t.c_cflag & ~(tcflag_t) (CSIZE | PARENB)) | CS8;
            t.c_cc[VMIN] = 1;
            t.c_cc[VTIME] = 0;
            changed = 1;
        } else if (strcmp(a, "-raw") == 0 || strcmp(a, "cooked") == 0) {
            t.c_iflag |= BRKINT | ICRNL | IXON;
            t.c_oflag |= OPOST;
            t.c_lflag |= ISIG | ICANON | IEXTEN;
            changed = 1;
        } else if (strcmp(a, "sane") == 0) {
            sane(&t);
            changed = 1;
        } else if (strcmp(a, "cbreak") == 0) {
            t.c_lflag &= ~(tcflag_t) ICANON;
            changed = 1;
        } else if (strcmp(a, "-cbreak") == 0) {
            t.c_lflag |= ICANON;
            changed = 1;
        } else if (strcmp(a, "nl") == 0) {
            t.c_iflag &= ~(tcflag_t) ICRNL;
            t.c_oflag &= ~(tcflag_t) ONLCR;
            changed = 1;
        } else if (strcmp(a, "-nl") == 0) {
            t.c_iflag |= ICRNL;
            t.c_oflag |= ONLCR;
            changed = 1;
        } else if (strcmp(a, "ek") == 0) {
            t.c_cc[VERASE] = 127;
            t.c_cc[VKILL] = 21;
            changed = 1;
        } else if (strlen(a) == 3 && strncmp(a, "cs", 2) == 0 && a[2] >= '5' && a[2] <= '8') {
            t.c_cflag = (t.c_cflag & ~(tcflag_t) CSIZE) | (tcflag_t) ((a[2] - '5') << 4);
            changed = 1;
        } else if (isdigit((unsigned char) a[0]) && strchr(a, ':') == NULL) {
            unsigned long b = strtoul(a, NULL, 10);
            size_t s;

            for (s = 0; s < sizeof(speeds) / sizeof(speeds[0]); s++)
                if (speeds[s].baud == b)
                    break;
            if (s == sizeof(speeds) / sizeof(speeds[0])) {
                fprintf(stderr, "stty: invalid speed '%s'\n", a);
                return 1;
            }
            cfsetispeed(&t, speeds[s].code);
            cfsetospeed(&t, speeds[s].code);
            changed = 1;
        } else if (strchr(a, ':') != NULL && parse_saved(a, &t) == 0) {
            changed = 1;
        } else {
            fprintf(stderr, "stty: invalid argument '%s'\n", a);
            return 1;
        }
    }
    if (changed && tcsetattr(fd, TCSADRAIN, &t) < 0)
        die(devname);
    if (wschanged && ioctl(fd, TIOCSWINSZ, &ws) < 0)
        die(devname);
    return 0;
}
