/* inotify: who watches files and directories hears what happens to them */

#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "t.h"

static int in;

/* Everything that is waiting, as "watch:event[/name] ..." */
static const char *events(void)
{
    static const struct { unsigned bit; const char *name; } names[] = {
        { IN_ACCESS, "access" }, { IN_MODIFY, "modify" }, { IN_ATTRIB, "attrib" }, { IN_CLOSE_WRITE, "closew" },
        { IN_CLOSE_NOWRITE, "close" }, { IN_OPEN, "open" }, { IN_MOVED_FROM, "from" }, { IN_MOVED_TO, "to" },
        { IN_CREATE, "create" }, { IN_DELETE, "delete" }, { IN_DELETE_SELF, "gone" }, { IN_MOVE_SELF, "moved" },
        { IN_UNMOUNT, "unmount" }, { IN_Q_OVERFLOW, "overflow" }, { IN_IGNORED, "ignored" }, { IN_ISDIR, "dir" },
    };
    static char out[2000];
    char buf[4096] __attribute__((aligned(4)));
    ssize_t n;
    size_t len = 0;

    out[0] = '\0';
    while ((n = read(in, buf, sizeof buf)) > 0)
        for (char *p = buf; p < buf + n;) {
            struct inotify_event *e = (struct inotify_event *) p;

            len += (size_t) snprintf(out + len, sizeof out - len, "%s%d", len ? " " : "", e->wd);
            for (unsigned i = 0; i < sizeof names / sizeof *names; i++)
                if (e->mask & names[i].bit)
                    len += (size_t) snprintf(out + len, sizeof out - len, ":%s", names[i].name);
            if (e->len)
                len += (size_t) snprintf(out + len, sizeof out - len, "/%s", e->name);
            p += sizeof *e + e->len;
        }
    CHECK(n < 0 && errno == EAGAIN, "read: %zd", n);
    return out;
}

#define IS(want) do { const char *got = events(); CHECK(!strcmp(got, want), "%s, not %s", got, want); } while (0)
#define ALL (IN_ALL_EVENTS & ~(IN_OPEN | IN_ACCESS | IN_CLOSE_NOWRITE))

static void in_dir(const char *dir)
{
    char other[64], cmd[64];
    struct inotify_event ev[8];
    int fd, wd, fwd, n;

    snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
    system(cmd);
    CHECK(mkdir(dir, 0755) == 0 && chdir(dir) == 0, "mkdir %s", dir);
    in = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    CHECK(in >= 0 && (fcntl(in, F_GETFD) & FD_CLOEXEC), "init");
    wd = inotify_add_watch(in, dir, ALL);
    CHECK(wd == 1, "watch %d", wd);
    IS("");
    fd = open("a", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    IS("1:create/a");
    write(fd, "xx", 2);
    write(fd, "yy", 2);
    IS("1:modify/a");
    fchmod(fd, 0600);
    ftruncate(fd, 1);
    close(fd);
    IS("1:attrib/a 1:modify/a 1:closew/a");
    chmod("a", 0644);
    truncate("a", 0);
    IS("1:attrib/a 1:modify/a");
    fd = open("a", O_RDONLY);
    read(fd, cmd, 1);
    close(fd);
    IS("");
    fwd = inotify_add_watch(in, "a", IN_ALL_EVENTS);
    CHECK(fwd == 2, "second watch %d", fwd);
    fd = open("a", O_RDWR);
    write(fd, "abc", 3);
    pread(fd, cmd, 3, 0);
    close(fd);
    IS("2:open 2:modify 1:modify/a 2:access 2:closew 1:closew/a");
    mkdir("sub", 0755);
    snprintf(other, sizeof other, "%s/sub/b", dir);
    rename("a", other);
    IS("1:create:dir/sub 1:from/a 2:moved");
    fd = open(other, O_WRONLY);     /* not in the directory anymore */
    write(fd, "z", 1);
    close(fd);
    IS("2:open 2:modify 2:closew");
    rename(other, "c");
    CHECK(ioctl(in, FIONREAD, &n) == 0 && n > 32, "FIONREAD");
    CHECK(read(in, ev, 8) < 0 && errno == EINVAL, "too small");
    IS("1:to/c 2:moved");
    if (link("c", "d") == 0) {
        IS("1:create/d 2:attrib");
        unlink("d");
        IS("1:delete/d 2:attrib");
    }
    /* Both halves have the same cookie */
    rename("c", "a");
    n = (int) read(in, ev, 32);
    CHECK(n == 32 && ev[0].mask == IN_MOVED_FROM && ev[0].cookie != 0, "from");
    n = ev[0].cookie;
    CHECK(read(in, ev, 32) == 32 && ev[0].mask == IN_MOVED_TO && (int) ev[0].cookie == n, "to");
    events();
    close(creat("e", 0644));
    events();
    rename("e", "a");               /* over the watched file */
    IS("1:from/e 1:to/a 2:gone 2:ignored");
    CHECK(inotify_rm_watch(in, fwd) < 0 && errno == EINVAL, "no such watch");
    unlink("a");
    rmdir("sub");
    IS("1:delete/a 1:delete:dir/sub");
    /* Masks */
    CHECK(inotify_add_watch(in, dir, IN_CREATE | IN_MASK_CREATE) < 0 && errno == EEXIST, "IN_MASK_CREATE");
    CHECK(inotify_add_watch(in, dir, IN_DELETE | IN_ONESHOT) == wd, "same watch");
    close(creat("f", 0644));
    unlink("f");
    IS("1:delete/f 1:ignored");
    CHECK(inotify_add_watch(in, dir, IN_DELETE_SELF) == 3, "new number");
    chdir("/");
    rmdir(dir);
    IS("3:gone:dir 3:ignored");
    close(in);
}

static void others(void)
{
    struct pollfd p;
    struct inotify_event ev;
    int st, n = 0;
    pid_t pid;
    char buf[4096], name[32];
    ssize_t r;

    in = inotify_init();
    p.fd = in;
    p.events = POLLIN;
    CHECK(inotify_add_watch(in, "/none", IN_ALL_EVENTS) < 0 && errno == ENOENT, "missing");
    CHECK(inotify_add_watch(in, "/etc/passwd", IN_ALL_EVENTS | IN_ONLYDIR) < 0 && errno == ENOTDIR, "IN_ONLYDIR");
    CHECK(inotify_add_watch(in, "/etc", 0) < 0 && errno == EINVAL, "nothing");
    CHECK(inotify_add_watch(0, "/etc", IN_CREATE) < 0 && errno == EINVAL, "not an instance");
    CHECK(inotify_add_watch(in, "/tmp", IN_CREATE) == 1, "watch");
    CHECK(poll(&p, 1, 0) == 0, "nothing yet");
    pid = fork();
    if (pid == 0) {
        usleep(50000);
        close(creat("/tmp/n1", 0644));
        _exit(setuid(1234) || inotify_add_watch(in, "/root", IN_CREATE) != -1 || errno != EACCES);
    }
    CHECK(poll(&p, 1, 5000) == 1 && p.revents == POLLIN, "poll");
    CHECK(read(in, buf, sizeof buf) == 32, "event");
    pid = (waitpid(pid, &st, 0), fork());
    CHECK(st == 0, "another user: %x", st);
    if (pid == 0) {
        usleep(50000);
        unlink("/tmp/n1");
        close(creat("/tmp/n1", 0644));
        _exit(0);
    }
    CHECK(read(in, buf, sizeof buf) == 32 && !strcmp(((struct inotify_event *) buf)->name, "n1"), "blocking read");
    waitpid(pid, &st, 0);
    /* Too many */
    fcntl(in, F_SETFL, O_NONBLOCK);
    for (int i = 0; i < 5000; i++) {
        snprintf(name, sizeof name, "/tmp/n%d", i & 1);
        unlink(name);
        close(creat(name, 0644));
    }
    ev.mask = 0;
    while ((r = read(in, buf, sizeof buf)) > 0)
        for (char *e = buf; e < buf + r; n++) {
            memcpy(&ev, e, sizeof ev);
            e += sizeof ev + ev.len;
        }
    CHECK(n == 4097 && ev.mask == IN_Q_OVERFLOW && ev.wd == -1, "overflow: %d", n);
    unlink("/tmp/n0");
    unlink("/tmp/n1");
    /* A watch doesn't keep a filesystem mounted */
    mkdir("/tmp/m", 0755);
    CHECK(mount("none", "/tmp/m", "tmpfs", 0, NULL) == 0, "mount");
    CHECK(inotify_add_watch(in, "/tmp/m", IN_CREATE) == 2, "watch the root");
    close(creat("/tmp/m/x", 0644));
    CHECK(inotify_add_watch(in, "/tmp/m/x", IN_MODIFY) == 3, "watch a file");
    IS("1:create:dir/m 2:create/x");
    CHECK(umount("/tmp/m") == 0, "umount");
    IS("3:unmount 3:ignored 2:unmount 2:ignored");
    rmdir("/tmp/m");
    close(in);
}

int main(void)
{
    in_dir("/tmp/ino");
    in_dir("/inotest");
    if (access("/fat", W_OK) == 0)
        in_dir("/fat/inotest");
    others();
    return t_done("inotify");
}
