/*
 * Helpers of the auth suite (users, permissions, login programs).
 *
 * CHECK stops the test. AS(uid, gid, body) runs body in a child with that
 * identity and expects it to end well. struct term is a program on a pseudo
 * terminal: expect() what it writes, say() what is typed.
 */
#ifndef TESTS_AUTH_H
#define TESTS_AUTH_H

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <pty.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

#define UNUSED __attribute__((unused))

static UNUSED void failed(const char *file, int line, const char *what)
{
    fprintf(stderr, "%s:%d: %s (uid %d, errno %s)\n", file, line, what, (int) geteuid(), strerror(errno));
    exit(1);
}

#define CHECK(cond) \
    do { if (!(cond)) failed(__FILE__, __LINE__, #cond); } while (0)
/* The call fails with this errno */
#define FAILS(call, err) \
    do { errno = 0; if ((long) (call) != -1 || errno != (err)) failed(__FILE__, __LINE__, #call " fails with " #err); } while (0)

#define AS(u, g, body) \
    do { \
        pid_t as_pid; \
        int as_status; \
        fflush(NULL); \
        as_pid = fork(); \
        if (as_pid == 0) { \
            CHECK(setgroups(0, NULL) == 0 && setgid(g) == 0 && setuid(u) == 0); \
            { body } \
            _exit(0); \
        } \
        CHECK(as_pid > 0 && waitpid(as_pid, &as_status, 0) == as_pid); \
        if (as_status != 0) \
            failed(__FILE__, __LINE__, "child as " #u); \
    } while (0)

/* Runs a shell command; its exit status */
static UNUSED int sh(const char *cmd)
{
    int st = system(cmd);

    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

static UNUSED void put_file(const char *path, const char *text, mode_t mode, uid_t uid, gid_t gid)
{
    int fd;

    unlink(path);
    fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    CHECK(fd >= 0 && write(fd, text, strlen(text)) == (ssize_t) strlen(text));
    CHECK(fchown(fd, uid, gid) == 0 && fchmod(fd, mode) == 0 && close(fd) == 0);
}

static UNUSED void copy_program(const char *from, const char *to, mode_t mode, uid_t uid, gid_t gid)
{
    static char buf[65536];
    int in = open(from, O_RDONLY), out;
    ssize_t n;

    unlink(to);
    out = open(to, O_WRONLY | O_CREAT | O_EXCL, 0600);
    CHECK(in >= 0 && out >= 0);
    while ((n = read(in, buf, sizeof(buf))) > 0)
        CHECK(write(out, buf, (size_t) n) == n);
    CHECK(n == 0 && fchown(out, uid, gid) == 0 && fchmod(out, mode) == 0);
    close(in);
    close(out);
}

/* ---- users of the test, gone at its end ---- */

static UNUSED pid_t main_pid;

static UNUSED void remove_users(void)
{
    if (getpid() == main_pid) {
        sh("userdel -r tina 2>/dev/null; userdel -r gino 2>/dev/null; groupdel tgrp 2>/dev/null");
    }
}

/* tina (2001, password tina-pw1, group wheel) and gino (2002, gino-pw2) */
static UNUSED void make_users(void)
{
    main_pid = getpid();
    remove_users();
    atexit(remove_users);
    CHECK(sh("useradd -m -u 2001 -G wheel tina && useradd -m -u 2002 gino") == 0);
    CHECK(sh("printf 'tina:tina-pw1\\ngino:gino-pw2\\n' | chpasswd") == 0);
}

/* ---- programs on a terminal ---- */

struct term {
    int fd;
    pid_t pid;
    char buf[16384];
    size_t len;
};

/* uid < 0: as root with everything as it is; else a session of that user */
static UNUSED void term_start(struct term *t, long uid, char *const argv[])
{
    struct passwd *pw = uid >= 0 ? getpwuid((uid_t) uid) : NULL;

    CHECK(uid < 0 || pw != NULL);
    t->len = 0;
    fflush(NULL);
    t->pid = forkpty(&t->fd, NULL, NULL, NULL);
    CHECK(t->pid >= 0);
    if (t->pid == 0) {
        if (pw != NULL) {
            CHECK(fchown(0, pw->pw_uid, 5) == 0);
            CHECK(initgroups(pw->pw_name, pw->pw_gid) == 0 && setgid(pw->pw_gid) == 0 && setuid(pw->pw_uid) == 0);
        }
        execvp(argv[0], argv);
        _exit(127);
    }
}

#define TERM_START(t, uid, ...) term_start(t, uid, (char *const[]){ __VA_ARGS__, NULL })

static UNUSED void term_expect(struct term *t, const char *what, int line)
{
    for (;;) {
        struct pollfd p = { t->fd, POLLIN, 0 };
        char *f = memmem(t->buf, t->len, what, strlen(what));
        ssize_t r = 0;

        if (f != NULL) {
            t->len -= (size_t) (f + strlen(what) - t->buf);
            memmove(t->buf, f + strlen(what), t->len);
            return;
        }
        if (poll(&p, 1, 8000) > 0)
            r = read(t->fd, t->buf + t->len, sizeof(t->buf) - t->len);
        if (r <= 0) {
            fprintf(stderr, "line %d: waiting for '%s', got '%.*s'\n", line, what, (int) t->len, t->buf);
            exit(1);
        }
        t->len += (size_t) r;
    }
}

#define EXPECT(t, what) term_expect(t, what, __LINE__)

static UNUSED void say(struct term *t, const char *s)
{
    CHECK(write(t->fd, s, strlen(s)) == (ssize_t) strlen(s));
}

/* Everything up to the end; the exit status */
static UNUSED int term_end(struct term *t)
{
    int st;

    while (t->len < sizeof(t->buf) - 1) {
        ssize_t r = read(t->fd, t->buf + t->len, sizeof(t->buf) - 1 - t->len);

        if (r <= 0)
            break;
        t->len += (size_t) r;
    }
    t->buf[t->len] = '\0';
    CHECK(waitpid(t->pid, &st, 0) == t->pid);
    close(t->fd);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

#endif
