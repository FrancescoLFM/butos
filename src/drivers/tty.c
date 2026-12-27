#include <drivers/tty.h>
#include <drivers/console.h>
#include <drivers/keyboard.h>
#include <fs/vfs.h>
#include <arch/cpu.h>
#include <arch/uaccess.h>
#include <proc/sched.h>
#include <proc/signal.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/ioctl.h>
#include <butos/poll.h>
#include <butos/time.h>

/* In canonical mode an EOF_MARK in rbuf ends a line without a newline (VEOF) */
#define EOF_MARK    0x100
#define CTRL(c)     ((c) & 0x1F)

struct tty tty_console;
struct tty tty_serial;

void tty_init(struct tty *t, const char *name, void (*output)(struct tty *, const char *, size_t),
              int rows, int cols)
{
    memset(t, 0, sizeof(*t));
    t->name = name;
    t->output = output;
    t->tios.c_iflag = ICRNL | IXON;
    t->tios.c_oflag = OPOST | ONLCR;
    t->tios.c_cflag = B38400 | CS8 | CREAD | HUPCL;
    t->tios.c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | IEXTEN | ECHOCTL;
    t->tios.c_cc[VINTR] = CTRL('C');
    t->tios.c_cc[VQUIT] = CTRL('\\');
    t->tios.c_cc[VERASE] = 0x7F;
    t->tios.c_cc[VKILL] = CTRL('U');
    t->tios.c_cc[VEOF] = CTRL('D');
    t->tios.c_cc[VTIME] = 0;
    t->tios.c_cc[VMIN] = 1;
    t->tios.c_cc[VSTART] = CTRL('Q');
    t->tios.c_cc[VSTOP] = CTRL('S');
    t->tios.c_cc[VSUSP] = CTRL('Z');
    t->tios.c_cc[VEOL] = 0;
    t->tios.c_cc[VWERASE] = CTRL('W');
    t->tios.c_cc[VLNEXT] = CTRL('V');
    t->tios.c_ispeed = t->tios.c_ospeed = B38400;
    t->ws.ws_row = (unsigned short) rows;
    t->ws.ws_col = (unsigned short) cols;
}

/* ---- output ---- */

static void advance_column(int *col, unsigned char c)
{
    if (c == '\r' || c == '\n')
        *col = c == '\r' ? 0 : *col;
    else if (c == '\t')
        *col = (*col | 7) + 1;
    else if (c == '\b')
        *col = *col > 0 ? *col - 1 : 0;
    else if (c >= 0x20 && c != 0x7F && (c & 0xC0) != 0x80)
        (*col)++;
}

/* Output processing (OPOST) and column tracking, interrupts off */
static void process_out(struct tty *t, const char *buf, size_t n)
{
    char tmp[130];
    size_t k = 0;
    __b_tcflag_t oflag = t->tios.c_oflag;

    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char) buf[i];

        if ((oflag & OPOST) && c == '\n' && (oflag & ONLCR))
            tmp[k++] = '\r';
        else if ((oflag & OPOST) && c == '\r' && (oflag & OCRNL))
            c = '\n';
        tmp[k++] = (char) c;
        if (k >= 128) {
            t->output(t, tmp, k);
            for (size_t j = 0; j < k; j++)
                advance_column(&t->column, (unsigned char) tmp[j]);
            k = 0;
        }
    }
    if (k > 0) {
        t->output(t, tmp, k);
        for (size_t j = 0; j < k; j++)
            advance_column(&t->column, (unsigned char) tmp[j]);
    }
}

void tty_kwrite(struct tty *t, const char *buf, size_t n)
{
    process_out(t, buf, n);
}

static int is_ctl(unsigned char c)
{
    return (c < 0x20 && c != '\t' && c != '\n') || c == 0x7F;
}

static void echo_char(struct tty *t, unsigned char c)
{
    if ((t->tios.c_lflag & ECHOCTL) && is_ctl(c)) {
        char s[2] = { '^', (char) (c ^ 0x40) };

        process_out(t, s, 2);
        return;
    }
    process_out(t, (char *) &c, 1);
}

/* ---- input ---- */

static void wake_readers(struct tty *t)
{
    wake_up(&t->read_wait);
    wake_up(&poll_wait);
}

void tty_wake_room(struct tty *t)
{
    wake_up(&t->room_wait);
    wake_up(&poll_wait);
}

size_t tty_input_room(struct tty *t)
{
    if (!(t->tios.c_lflag & ICANON))
        return TTY_BUF - t->rcount;
    /* An endless line isn't worth waiting for: nobody can read it before its end */
    if (t->rcount == 0)
        return t->line_len + 1 < TTY_BUF ? TTY_BUF - 1 - t->line_len : 1;

    return t->rcount + t->line_len + 1 < TTY_BUF ? TTY_BUF - 1 - t->rcount - t->line_len : 0;
}

static void push(struct tty *t, uint16_t c)
{
    if (t->rcount < TTY_BUF) {
        t->rbuf[(t->rhead + t->rcount) % TTY_BUF] = c;
        t->rcount++;
    }
}

static void flush_input(struct tty *t)
{
    t->rcount = 0;
    t->rhead = 0;
    t->line_len = 0;
    t->lnext = 0;
    if (t->room != NULL)
        tty_wake_room(t);
}

static void commit_line(struct tty *t)
{
    for (size_t i = 0; i < t->line_len; i++)
        push(t, (unsigned char) t->line[i]);
    t->line_len = 0;
}

/* Removes the last character of the line being edited (a whole UTF-8 sequence) */
static void erase_char(struct tty *t)
{
    __b_tcflag_t lflag = t->tios.c_lflag;
    size_t len = t->line_len;
    unsigned char c;
    int width = 1;

    if (len == 0)
        return;
    do {
        len--;
    } while (len > 0 && ((unsigned char) t->line[len] & 0xC0) == 0x80);
    c = (unsigned char) t->line[len];

    if ((lflag & ECHO) && (lflag & ECHOE)) {
        if (c == '\t') {
            int col = t->line_column;

            for (size_t i = 0; i < len; i++) {
                unsigned char x = (unsigned char) t->line[i];

                if ((lflag & ECHOCTL) && is_ctl(x))
                    col += 2;
                else
                    advance_column(&col, x);
            }
            width = t->column - col;
        } else if (is_ctl(c)) {
            width = (lflag & ECHOCTL) ? 2 : 0;
        }
        for (int i = 0; i < width; i++)
            process_out(t, "\b \b", 3);
    } else if (lflag & ECHO) {
        echo_char(t, t->tios.c_cc[VERASE]);
    }
    t->line_len = len;
}

static void canon_input(struct tty *t, unsigned char c)
{
    __b_tcflag_t lflag = t->tios.c_lflag;
    __b_cc_t *cc = t->tios.c_cc;

    if (t->lnext) {
        t->lnext = 0;
        if ((lflag & ECHO) && (lflag & ECHOCTL))
            process_out(t, "\b", 1);
        goto store;
    }
    if ((lflag & IEXTEN) && cc[VLNEXT] && c == cc[VLNEXT]) {
        t->lnext = 1;
        if ((lflag & ECHO) && (lflag & ECHOCTL))
            process_out(t, "^", 1);
        return;
    }
    if ((cc[VERASE] && c == cc[VERASE]) || c == '\b') {
        erase_char(t);
        return;
    }
    if ((lflag & IEXTEN) && cc[VWERASE] && c == cc[VWERASE]) {
        while (t->line_len > 0 && (t->line[t->line_len - 1] == ' ' || t->line[t->line_len - 1] == '\t'))
            erase_char(t);
        while (t->line_len > 0 && t->line[t->line_len - 1] != ' ' && t->line[t->line_len - 1] != '\t')
            erase_char(t);
        return;
    }
    if (cc[VKILL] && c == cc[VKILL]) {
        if ((lflag & ECHO) && (lflag & ECHOE)) {
            while (t->line_len > 0)
                erase_char(t);
        } else {
            t->line_len = 0;
            if (lflag & ECHO) {
                echo_char(t, c);
                if (lflag & ECHOK)
                    process_out(t, "\n", 1);
            }
        }
        t->line_len = 0;
        return;
    }
    if (cc[VEOF] && c == cc[VEOF]) {
        commit_line(t);
        push(t, EOF_MARK);
        wake_readers(t);
        return;
    }

store:
    if (t->line_len == 0)
        t->line_column = t->column;
    if (c == '\n' || (cc[VEOL] && c == cc[VEOL])) {
        t->line[t->line_len++] = (char) c;
        if (lflag & ECHO)
            echo_char(t, c);
        else if ((lflag & ECHONL) && c == '\n')
            process_out(t, "\n", 1);
        commit_line(t);
        wake_readers(t);
        return;
    }
    /* The last byte of the buffer is kept for the newline */
    if (t->line_len >= TTY_BUF - 1)
        return;
    t->line[t->line_len++] = (char) c;
    if (lflag & ECHO)
        echo_char(t, c);
}

void tty_input(struct tty *t, char ch)
{
    unsigned char c = (unsigned char) ch;
    __b_tcflag_t iflag = t->tios.c_iflag, lflag = t->tios.c_lflag;
    __b_cc_t *cc = t->tios.c_cc;

    if (iflag & ISTRIP)
        c &= 0x7F;
    if (!t->lnext) {
        if (c == '\r') {
            if (iflag & IGNCR)
                return;
            if (iflag & ICRNL)
                c = '\n';
        } else if (c == '\n' && (iflag & INLCR)) {
            c = '\r';
        }
        /* No flow control: the stop and start characters are just dropped */
        if ((iflag & IXON) && c && (c == cc[VSTOP] || c == cc[VSTART]))
            return;
        if (lflag & ISIG) {
            int sig = 0;

            if (cc[VINTR] && c == cc[VINTR])
                sig = SIGINT;
            else if (cc[VQUIT] && c == cc[VQUIT])
                sig = SIGQUIT;
            else if (cc[VSUSP] && c == cc[VSUSP])
                sig = SIGTSTP;
            if (sig) {
                if (!(lflag & NOFLSH))
                    flush_input(t);
                if (lflag & ECHO)
                    echo_char(t, c);
                if (t->pgrp > 0)
                    signal_pgrp(t->pgrp, sig);
                wake_readers(t);
                return;
            }
        }
    }
    if (lflag & ICANON) {
        canon_input(t, c);
        return;
    }
    push(t, c);
    if (lflag & ECHO)
        echo_char(t, c);
    wake_readers(t);
}

/* ---- job control ---- */

static int sig_ignored_or_blocked(int sig)
{
    return current->sigactions[sig].sa_handler == BUTOS_SIG_IGN || (current_thread->blocked & SIGBIT(sig));
}

/* Background access to the controlling terminal: 0 to go on, or -errno */
static int check_bg(struct tty *t, int sig)
{
    struct process *p = current;

    if (p->ctty != t || t->pgrp <= 0 || p->pgid == t->pgrp)
        return 0;
    if (sig_ignored_or_blocked(sig))
        return sig == SIGTTIN ? -EIO : 0;
    signal_pgrp(p->pgid, sig);

    return -ERESTARTSYS;
}

static void set_ctty(struct tty *t, struct process *leader)
{
    t->sid = leader->sid;
    t->pgrp = leader->pgid;
    for (struct process *p = proc_list; p != NULL; p = p->next_all)
        if (p->sid == leader->sid && p->state != PROC_ZOMBIE && p->state != PROC_DEAD)
            p->ctty = t;
}

static void clear_ctty(struct tty *t, pid_t sid)
{
    for (struct process *p = proc_list; p != NULL; p = p->next_all)
        if (p->ctty == t && p->sid == sid)
            p->ctty = NULL;
    if (t->sid == sid) {
        t->sid = 0;
        t->pgrp = 0;
    }
}

void tty_session_exit(struct tty *t, pid_t sid)
{
    pid_t pgrp = t->pgrp;

    if (t->sid != sid)
        return;
    clear_ctty(t, sid);
    if (pgrp > 0) {
        signal_pgrp(pgrp, SIGHUP);
        signal_pgrp(pgrp, SIGCONT);
    }
}

void tty_hangup(struct tty *t)
{
    pid_t sid = t->sid, pgrp = t->pgrp;
    uint32_t flags = irq_save();

    t->hung = 1;
    if (sid > 0) {
        clear_ctty(t, sid);
        for (struct process *p = proc_list; p != NULL; p = p->next_all) {
            if (p->sid == sid && (p->pid == sid || (pgrp > 0 && p->pgid == pgrp))) {
                signal_send(p, SIGHUP);
                signal_send(p, SIGCONT);
            }
        }
    }
    wake_readers(t);
    tty_wake_room(t);
    irq_restore(flags);
}

/* ---- file ops ---- */

/* The position of a terminal has no meaning: it keeps the generation it was opened in */
static int is_revoked(const struct file *f)
{
    return f->offset != ((const struct tty *) f->priv)->generation;
}

static int is_hung(const struct file *f)
{
    return ((const struct tty *) f->priv)->hung || is_revoked(f);
}

static ssize_t tty_read(struct file *f, void *buf, size_t n, off_t *pos)
{
    struct tty *t = f->priv;
    char *out = buf;
    size_t done = 0;
    uint32_t flags;
    int err;

    (void) pos;
    if (n == 0 || is_revoked(f))
        return 0;
    err = check_bg(t, SIGTTIN);
    if (err)
        return err;
    flags = irq_save();
    if (t->tios.c_lflag & ICANON) {
        while (t->rcount == 0) {
            if (is_hung(f)) {
                irq_restore(flags);
                return 0;
            }
            if (f->flags & O_NONBLOCK) {
                irq_restore(flags);
                return -EAGAIN;
            }
            if (sleep_on(&t->read_wait, 0) == -EINTR) {
                irq_restore(flags);
                return -ERESTARTSYS;
            }
        }
        /* The input is for the new owner of the terminal */
        while (done < n && t->rcount > 0 && !is_revoked(f)) {
            uint16_t c = t->rbuf[t->rhead];

            t->rhead = (t->rhead + 1) % TTY_BUF;
            t->rcount--;
            if (c == EOF_MARK)
                break;
            out[done++] = (char) c;
            if (c == '\n' || (t->tios.c_cc[VEOL] && c == t->tios.c_cc[VEOL]))
                break;
        }
        irq_restore(flags);
        if (t->room != NULL)
            tty_wake_room(t);
        return (ssize_t) done;
    }

    {
        unsigned vmin = t->tios.c_cc[VMIN], vtime = t->tios.c_cc[VTIME];
        uint32_t tmo = vtime * (BUTOS_HZ / 10);

        if (is_hung(f)) {
            /* Only what is left */
        } else if (f->flags & O_NONBLOCK) {
            if (t->rcount == 0) {
                irq_restore(flags);
                return -EAGAIN;
            }
        } else if (vmin == 0 && vtime > 0) {
            if (t->rcount == 0) {
                err = sleep_on(&t->read_wait, tmo);
                if (err == -EINTR) {
                    irq_restore(flags);
                    return -ERESTARTSYS;
                }
            }
        } else if (vmin > 0) {
            size_t want = MIN((size_t) vmin, n);

            while (t->rcount < want && !is_hung(f)) {
                err = sleep_on(&t->read_wait, (vtime > 0 && t->rcount > 0) ? tmo : 0);
                if (err == -EINTR) {
                    if (t->rcount > 0)
                        break;
                    irq_restore(flags);
                    return -ERESTARTSYS;
                }
                if (err == -ETIMEDOUT)
                    break;
            }
        }
        /* The input is for the new owner of the terminal */
        while (done < n && t->rcount > 0 && !is_revoked(f)) {
            uint16_t c = t->rbuf[t->rhead];

            t->rhead = (t->rhead + 1) % TTY_BUF;
            t->rcount--;
            if (c != EOF_MARK)
                out[done++] = (char) c;
        }
    }
    irq_restore(flags);
    if (t->room != NULL)
        tty_wake_room(t);

    return (ssize_t) done;
}

static ssize_t tty_write(struct file *f, const void *buf, size_t n, off_t *pos)
{
    struct tty *t = f->priv;
    const char *in = buf;
    int err;

    (void) pos;
    if (t->tios.c_lflag & TOSTOP) {
        err = check_bg(t, SIGTTOU);
        if (err)
            return err;
    }
    for (size_t done = 0; done < n;) {
        size_t chunk = MIN(n - done, (size_t) 256);
        uint32_t flags = irq_save();

        err = is_hung(f) ? -EIO : 0;
        if (!err && t->room != NULL) {
            /* A newline may take two bytes */
            chunk = MIN(chunk, t->room(t) / 2);
            if (chunk == 0) {
                if (f->flags & O_NONBLOCK)
                    err = -EAGAIN;
                else if (sleep_on(&t->room_wait, 0) == -EINTR)
                    err = -ERESTARTSYS;
            }
        }
        if (!err)
            process_out(t, in + done, chunk);
        irq_restore(flags);
        if (err)
            return done ? (ssize_t) done : err;
        done += chunk;
    }

    return (ssize_t) n;
}

static int set_termios(struct tty *t, unsigned long request, unsigned long arg)
{
    struct termios tios;
    uint32_t flags;
    int was_canon;

    if (copy_from_user(&tios, (void *) arg, sizeof(tios)))
        return -EFAULT;
    flags = irq_save();
    was_canon = t->tios.c_lflag & ICANON;
    t->tios = tios;
    if (request == TCSETSF)
        flush_input(t);
    /* Leaving canonical mode hands the partial line to read() */
    if (was_canon && !(tios.c_lflag & ICANON) && t->line_len)
        commit_line(t);
    irq_restore(flags);
    wake_readers(t);

    return 0;
}

static int pgrp_in_session(pid_t pgrp, pid_t sid)
{
    for (struct process *p = proc_list; p != NULL; p = p->next_all)
        if (p->pgid == pgrp && p->sid == sid && p->state != PROC_ZOMBIE && p->state != PROC_DEAD)
            return 1;

    return 0;
}

static int put_int(unsigned long arg, int v)
{
    return copy_to_user((void *) arg, &v, sizeof(v)) ? -EFAULT : 0;
}

void tty_set_size(struct tty *t, const struct winsize *ws)
{
    int changed = ws->ws_row != t->ws.ws_row || ws->ws_col != t->ws.ws_col;

    t->ws = *ws;
    if (changed && t->pgrp > 0)
        signal_pgrp(t->pgrp, SIGWINCH);
}

int tty_control(struct tty *t, unsigned long request, unsigned long arg, int master)
{
    struct process *p = current;
    struct winsize ws;
    char name[16];
    pid_t pgrp;
    int err;

    if (t->hung)
        return -EIO;
    switch (request) {
    case TCGETS:
        return copy_to_user((void *) arg, &t->tios, sizeof(t->tios)) ? -EFAULT : 0;
    case TCSETS:
    case TCSETSW:
    case TCSETSF:
        err = check_bg(t, SIGTTOU);
        return err ? err : set_termios(t, request, arg);
    case TCFLSH:
        err = check_bg(t, SIGTTOU);
        if (err)
            return err;
        if (arg != TCIFLUSH && arg != TCOFLUSH && arg != TCIOFLUSH)
            return -EINVAL;
        if (arg != TCOFLUSH) {
            uint32_t flags = irq_save();

            flush_input(t);
            irq_restore(flags);
        }
        return 0;
    case TCSBRK:
    case TCXONC:
        return 0;
    case FIONREAD: {
        int n = 0;

        for (size_t i = 0; i < t->rcount; i++)
            if (t->rbuf[(t->rhead + i) % TTY_BUF] != EOF_MARK)
                n++;
        return put_int(arg, n);
    }
    case TIOCOUTQ:
        return put_int(arg, 0);
    case TIOCGWINSZ:
        return copy_to_user((void *) arg, &t->ws, sizeof(t->ws)) ? -EFAULT : 0;
    case TIOCSWINSZ:
        if (copy_from_user(&ws, (void *) arg, sizeof(ws)))
            return -EFAULT;
        tty_set_size(t, &ws);
        return 0;
    case TIOCGPGRP:
        if (p->ctty != t && !master)
            return -ENOTTY;
        return copy_to_user((void *) arg, &t->pgrp, sizeof(t->pgrp)) ? -EFAULT : 0;
    case TIOCGSID:
        if (p->ctty != t && !master)
            return -ENOTTY;
        return copy_to_user((void *) arg, &t->sid, sizeof(t->sid)) ? -EFAULT : 0;
    case TIOCSPGRP:
        if (p->ctty != t || t->sid != p->sid)
            return -ENOTTY;
        err = check_bg(t, SIGTTOU);
        if (err)
            return err;
        if (copy_from_user(&pgrp, (void *) arg, sizeof(pgrp)))
            return -EFAULT;
        if (pgrp <= 0)
            return -EINVAL;
        if (!pgrp_in_session(pgrp, p->sid))
            return -EPERM;
        t->pgrp = pgrp;
        return 0;
    case TIOCSCTTY:
        if (master)
            return -ENOTTY;
        if (p->ctty == t)
            return 0;
        if (p->pid != p->sid || p->ctty != NULL)
            return -EPERM;
        if (t->sid != 0) {
            /* Stealing it from another session needs arg 1 and the superuser */
            if (arg != 1 || !is_root())
                return -EPERM;
            clear_ctty(t, t->sid);
        }
        set_ctty(t, p);
        return 0;
    case TIOCNOTTY:
        if (p->ctty != t)
            return -ENOTTY;
        if (p->pid == p->sid)
            tty_session_exit(t, p->sid);
        else
            p->ctty = NULL;
        return 0;
    case TIOCVHANGUP: {
        uint32_t flags;

        if (!is_root())
            return -EPERM;
        flags = irq_save();
        t->generation++;
        flush_input(t);
        wake_readers(t);
        tty_wake_room(t);
        if (t == &tty_console)
            console_set_graphics(0);
        irq_restore(flags);
        return 0;
    }
    case KDSETMODE:
        if (t != &tty_console)
            return -ENOTTY;
        if (!is_root() && p->ctty != t)
            return -EPERM;
        if (arg != KD_TEXT && arg != KD_GRAPHICS)
            return -EINVAL;
        console_set_graphics(arg == KD_GRAPHICS);
        return 0;
    case KDGETMODE:
        if (t != &tty_console)
            return -ENOTTY;
        return put_int(arg, console_graphics() ? KD_GRAPHICS : KD_TEXT);
    case KDSETKEYMAP:
        if (t != &tty_console)
            return -ENOTTY;
        /* Whoever sits at the console */
        if (!is_root() && p->ctty != t)
            return -EPERM;
        if (strncpy_from_user(name, (const char *) arg, sizeof(name)) < 0)
            return -EFAULT;
        return keyboard_set_layout(name) ? -EINVAL : 0;
    case KDGETKEYMAP:
        if (t != &tty_console)
            return -ENOTTY;
        memset(name, 0, sizeof(name));
        strncpy(name, keyboard_layout(), sizeof(name) - 1);
        return copy_to_user((void *) arg, name, sizeof(name)) ? -EFAULT : 0;
    case KDLISTKEYMAP: {
        char list[256];

        if (t != &tty_console)
            return -ENOTTY;
        keyboard_list_layouts(list, sizeof(list));
        return copy_to_user((void *) arg, list, sizeof(list)) ? -EFAULT : 0;
    }
    default:
        return -ENOTTY;
    }
}

static int tty_ioctl(struct file *f, unsigned long request, unsigned long arg)
{
    return is_hung(f) ? -EIO : tty_control(f->priv, request, arg, 0);
}

static int tty_poll(struct file *f, int events)
{
    struct tty *t = f->priv;
    int revents = 0;

    if (t->rcount > 0 || is_hung(f))
        revents |= POLLIN;
    if (is_hung(f))
        revents |= POLLHUP;
    else if (t->room == NULL || t->room(t) >= 2)
        revents |= POLLOUT;

    return revents & (events | POLLHUP);
}

static void tty_close(struct file *f)
{
    struct tty *t = f->priv;

    if (t->opens > 0)
        t->opens--;
    if (t->opens == 0 && t->closed != NULL)
        t->closed(t);
}

static const struct file_ops tty_file_ops = {
    .read = tty_read,
    .write = tty_write,
    .ioctl = tty_ioctl,
    .poll = tty_poll,
    .stat = vnode_file_stat,
    .close = tty_close,
};

int tty_open(struct tty *t, struct file *f)
{
    struct process *p = current;

    f->ops = &tty_file_ops;
    f->priv = t;
    f->offset = t->generation;
    t->opens++;
    if (!(f->flags & O_NOCTTY) && p->pid != INIT_PID && p->pid == p->sid && p->ctty == NULL && t->sid == 0)
        set_ctty(t, p);

    return 0;
}

int tty_open_ctty(struct file *f)
{
    if (current->ctty == NULL)
        return -ENXIO;

    return tty_open(current->ctty, f);
}
