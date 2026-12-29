/* The editor's self-checks (buffer editing, search, cut/paste, save/load), and its terminal */
#include <poll.h>
#include <pty.h>
#include <string.h>
#include "sht.h"

#define CHECK(cond) \
    do { if (!(cond)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); exit(1); } } while (0)

static int fd;

/* Waits for a text on the screen. 0 if it doesn't come */
static int seen(const char *text)
{
    static char buf[65536];
    static size_t len;
    struct pollfd p = { fd, POLLIN, 0 };
    ssize_t n;

    for (;;) {
        char *at = strstr(buf, text);

        if (at != NULL) {
            at += strlen(text);
            len -= at - buf;
            memmove(buf, at, len + 1);
            return 1;
        }
        if (len > sizeof(buf) / 2) {
            memmove(buf, buf + len - 256, 257);
            len = 256;
        }
        if (poll(&p, 1, 10000) <= 0 || (n = read(fd, buf + len, sizeof(buf) - 1 - len)) <= 0)
            return 0;
        len += (size_t) n;
        buf[len] = '\0';
    }
}

static void type(const char *s)
{
    CHECK(write(fd, s, strlen(s)) == (ssize_t) strlen(s));
}

/* A shell inside the editor, on a pseudo terminal of 24 rows: 11 are its own */
static void terminal(void)
{
    struct winsize ws = { 24, 80, 0, 0 };
    int st;
    pid_t pid = forkpty(&fd, NULL, NULL, &ws);

    CHECK(pid >= 0);
    if (pid == 0) {
        execl("/usr/bin/texted", "texted", "/tmp/texted-term.c", (char *) NULL);
        _exit(127);
    }
    CHECK(seen("^T terminal"));
    type("\x14");                       /* Ctrl+T */
    CHECK(seen("closes it"));
    type("echo $((40+2))-$(stty size)-$(pwd)\r");
    CHECK(seen("42-11 80-/tmp"));
    type("\x14");
    CHECK(seen("^T terminal"));
    type("int x;");
    CHECK(seen("[modified]") && seen("Col 7"));
    type("\x14");
    CHECK(seen("closes it"));           /* or what is seen next may be older than the key */
    type("exit\r");                     /* the shell ends: only the text is left */
    CHECK(seen("^T terminal"));
    type("\x11y");                      /* Ctrl+Q, without saving */
    CHECK(waitpid(pid, &st, 0) == pid && st == 0);
    close(fd);
}

int main(void)
{
    EXPECT_OUT("texted self-test: ok\n", 0, NULL, "/usr/bin/texted", "--self-test");
    EXPECT_OUT("", 1, NULL, "/usr/bin/edit", "/tmp/x");     /* not a terminal: refuses */
    terminal();
    return prog_done("sh/texted");
}
