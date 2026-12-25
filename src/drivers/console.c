#include <drivers/console.h>
#include <drivers/vga.h>
#include <drivers/serial.h>
#include <drivers/keyboard.h>
#include <arch/cpu.h>
#include <arch/uaccess.h>
#include <proc/sched.h>
#include <proc/signal.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/termios.h>
#include <butos/ioctl.h>
#include <butos/poll.h>
#include <butos/time.h>

/* Cooked input ready for read(); in canonical mode an EOF_MARK ends a line without a newline */
#define EOF_MARK    0x100

static uint16_t ready[CONSOLE_INPUT_MAX];
static size_t ready_head, ready_count;
/* Line being edited (canonical mode) */
static char line[CONSOLE_INPUT_MAX];
static size_t line_len;

static struct termios tios;
static pid_t fg_pgrp;
static struct wait_queue read_wait;

void console_init(void)
{
    memset(&tios, 0, sizeof(tios));
    tios.c_iflag = ICRNL | IXON;
    tios.c_oflag = OPOST | ONLCR;
    tios.c_cflag = B38400 | CS8 | CREAD | HUPCL;
    tios.c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | IEXTEN | ECHOCTL;
    tios.c_cc[VINTR] = 0x03;
    tios.c_cc[VQUIT] = 0x1C;
    tios.c_cc[VERASE] = 0x7F;
    tios.c_cc[VKILL] = 0x15;
    tios.c_cc[VEOF] = 0x04;
    tios.c_cc[VTIME] = 0;
    tios.c_cc[VMIN] = 1;
    tios.c_cc[VSTART] = 0x11;
    tios.c_cc[VSTOP] = 0x13;
    tios.c_cc[VSUSP] = 0x1A;
    tios.c_ispeed = tios.c_ospeed = B38400;
}

static void vga_putc(uint8_t color, char c)
{
    switch (c) {
    case '\n':
        vga_newline();
        vga_allign_left();
        break;
    case '\r':
        vga_allign_left();
        break;
    case '\b':
        vga_pointer_inc(-1);
        break;
    case '\t':
        vga_tab();
        break;
    case 0x07:
        break;
    default:
        vga_write(color, c);
        vga_pointer_inc(1);
        break;
    }
}

void console_putc(uint8_t color, char c)
{
    vga_putc(color, c);
    if (c == '\n')
        serial_putc('\r');
    serial_putc(c);
}

/* Echo of an erased character */
static void console_erase(void)
{
    uint32_t flags = irq_save();

    vga_putc(STD_COLOR, '\b');
    vga_write(STD_COLOR, ' ');
    serial_putc('\b');
    serial_putc(' ');
    serial_putc('\b');
    irq_restore(flags);
}

static void echo(char c)
{
    if (!(tios.c_lflag & ECHO))
        return;
    if ((unsigned char) c < 0x20 && c != '\n' && c != '\t' && (tios.c_lflag & ECHOCTL)) {
        console_putc(STD_COLOR, '^');
        console_putc(STD_COLOR, (char) (c + '@'));
        return;
    }
    console_putc(STD_COLOR, c);
}

static void ready_push(uint16_t c)
{
    if (ready_count < CONSOLE_INPUT_MAX) {
        ready[(ready_head + ready_count) % CONSOLE_INPUT_MAX] = c;
        ready_count++;
    }
}

static void input_wake(void)
{
    wake_up(&read_wait);
    wake_up(&poll_wait);
}

static int console_signal(char c)
{
    int sig = 0;

    if (!(tios.c_lflag & ISIG))
        return 0;
    if ((unsigned char) c == tios.c_cc[VINTR])
        sig = SIGINT;
    else if ((unsigned char) c == tios.c_cc[VQUIT])
        sig = SIGQUIT;
    else if ((unsigned char) c == tios.c_cc[VSUSP])
        sig = SIGTSTP;
    if (!sig)
        return 0;
    echo(c);
    if (tios.c_lflag & ECHO)
        console_putc(STD_COLOR, '\n');
    line_len = 0;
    ready_count = 0;
    if (fg_pgrp > 0)
        signal_pgrp(fg_pgrp, sig);

    return 1;
}

/* Called with interrupts disabled from the keyboard and serial handlers */
void console_input(char c)
{
    if (c == '\r' && (tios.c_iflag & ICRNL))
        c = '\n';
    if (console_signal(c))
        return;

    if (!(tios.c_lflag & ICANON)) {
        ready_push((unsigned char) c);
        echo(c);
        input_wake();
        return;
    }

    if ((unsigned char) c == tios.c_cc[VERASE] || c == '\b') {
        if (line_len > 0) {
            line_len--;
            if (tios.c_lflag & ECHO)
                console_erase();
        }
        return;
    }
    if ((unsigned char) c == tios.c_cc[VKILL]) {
        while (line_len > 0) {
            line_len--;
            if (tios.c_lflag & ECHO)
                console_erase();
        }
        return;
    }
    if ((unsigned char) c == tios.c_cc[VEOF]) {
        for (size_t i = 0; i < line_len; i++)
            ready_push((unsigned char) line[i]);
        ready_push(EOF_MARK);
        line_len = 0;
        input_wake();
        return;
    }
    /* The last byte of the line is kept for the newline */
    if (c != '\n' && line_len >= CONSOLE_INPUT_MAX - 1)
        return;
    line[line_len++] = c;
    echo(c);
    if (c == '\n') {
        for (size_t i = 0; i < line_len; i++)
            ready_push((unsigned char) line[i]);
        line_len = 0;
        input_wake();
    }
}

static ssize_t console_read(struct file *f, void *buf, size_t n, off_t *pos)
{
    char *out = buf;
    size_t done = 0;
    uint32_t flags;

    (void) pos;
    if (n == 0)
        return 0;
    flags = irq_save();
    while (ready_count == 0) {
        int err;

        if ((f->flags & O_NONBLOCK) || (!(tios.c_lflag & ICANON) && tios.c_cc[VMIN] == 0 &&
                                         tios.c_cc[VTIME] == 0)) {
            irq_restore(flags);
            return (f->flags & O_NONBLOCK) ? -EAGAIN : 0;
        }
        err = sleep_on(&read_wait, (!(tios.c_lflag & ICANON) && tios.c_cc[VMIN] == 0) ?
                                   (uint32_t) tios.c_cc[VTIME] * (BUTOS_HZ / 10) : 0);
        if (err == -EINTR) {
            irq_restore(flags);
            return -ERESTARTSYS;
        }
        if (err == -ETIMEDOUT) {
            irq_restore(flags);
            return 0;
        }
    }
    while (done < n && ready_count > 0) {
        uint16_t c = ready[ready_head];

        ready_head = (ready_head + 1) % CONSOLE_INPUT_MAX;
        ready_count--;
        if (c == EOF_MARK)
            break;
        out[done++] = (char) c;
        if (c == '\n' && (tios.c_lflag & ICANON))
            break;
    }
    irq_restore(flags);

    return (ssize_t) done;
}

static ssize_t console_write(struct file *f, const void *buf, size_t n, off_t *pos)
{
    const char *in = buf;

    (void) f;
    (void) pos;
    for (size_t i = 0; i < n; i++) {
        uint32_t flags = irq_save();
        console_putc(STD_COLOR, in[i]);
        irq_restore(flags);
    }

    return (ssize_t) n;
}

static int console_ioctl(struct file *f, unsigned long request, unsigned long arg)
{
    struct winsize ws;
    struct termios t;
    char name[16];
    pid_t pgrp;
    int n;

    (void) f;
    switch (request) {
    case TCGETS:
        return copy_to_user((void *) arg, &tios, sizeof(tios));
    case TCSETS:
    case TCSETSW:
    case TCSETSF:
        if (copy_from_user(&t, (void *) arg, sizeof(t)))
            return -EFAULT;
        {
            uint32_t flags = irq_save();
            int was_canon = tios.c_lflag & ICANON;

            tios = t;
            if (request == TCSETSF) {
                ready_count = 0;
                line_len = 0;
            }
            /* Leaving canonical mode hands out the partial line */
            if (was_canon && !(tios.c_lflag & ICANON) && line_len) {
                for (size_t i = 0; i < line_len; i++)
                    ready_push((unsigned char) line[i]);
                line_len = 0;
            }
            irq_restore(flags);
        }
        return 0;
    case TCFLSH:
        ready_count = 0;
        line_len = 0;
        return 0;
    case TIOCGWINSZ:
        memset(&ws, 0, sizeof(ws));
        ws.ws_row = VGA_ROWS;
        ws.ws_col = VGA_COLS;
        return copy_to_user((void *) arg, &ws, sizeof(ws));
    case TIOCSWINSZ:
        return 0;
    case TIOCGPGRP:
        pgrp = fg_pgrp > 0 ? fg_pgrp : current->pgid;
        return copy_to_user((void *) arg, &pgrp, sizeof(pgrp));
    case TIOCSPGRP:
        if (copy_from_user(&pgrp, (void *) arg, sizeof(pgrp)))
            return -EFAULT;
        if (pgrp <= 0)
            return -EINVAL;
        fg_pgrp = pgrp;
        return 0;
    case TIOCSCTTY:
    case TIOCNOTTY:
        return 0;
    case FIONREAD:
        n = (int) ready_count;
        return copy_to_user((void *) arg, &n, sizeof(n));
    case KDSETKEYMAP:
        if (strncpy_from_user(name, (const char *) arg, sizeof(name)) < 0)
            return -EFAULT;
        return keyboard_set_layout(name) ? -EINVAL : 0;
    case KDGETKEYMAP:
        memset(name, 0, sizeof(name));
        strncpy(name, keyboard_layout(), sizeof(name) - 1);
        return copy_to_user((void *) arg, name, sizeof(name));
    case KDLISTKEYMAP: {
        char list[256];
        keyboard_list_layouts(list, sizeof(list));
        return copy_to_user((void *) arg, list, sizeof(list));
    }
    default:
        return -ENOTTY;
    }
}

static int console_poll(struct file *f, int events)
{
    int revents = POLLOUT;

    (void) f;
    if (ready_count > 0)
        revents |= POLLIN;

    return revents & events;
}

static int console_stat(struct file *f, struct stat *st)
{
    memset(st, 0, sizeof(*st));
    st->st_dev = 2;
    st->st_ino = 2;
    st->st_mode = S_IFCHR | 0620;
    st->st_nlink = 1;
    st->st_rdev = (f->path != NULL && !strcmp(f->path, "/dev/tty")) ? (5 << 8) : ((5 << 8) | 1);
    st->st_blksize = 1024;

    return 0;
}

static const struct file_ops console_ops = {
    .read = console_read,
    .write = console_write,
    .ioctl = console_ioctl,
    .poll = console_poll,
    .stat = console_stat,
};

int console_open(int flags, const char *path, struct file **out)
{
    struct file *f = file_alloc(&console_ops, flags, S_IFCHR | 0620, NULL, path);

    if (f == NULL)
        return -ENOMEM;
    *out = f;

    return 0;
}
