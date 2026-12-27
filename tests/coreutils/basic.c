/* echo, printf, true, false, basename, dirname, seq, yes, sleep */

#include "cut.h"
#include <time.h>

static void echo(void)
{
    OUT("\n", 0, NULL, B("echo"));
    OUT("a b  c\n", 0, NULL, B("echo"), "a", "b ", "c");
    OUT("x", 0, NULL, B("echo"), "-n", "x");
    OUT("-e x\n", 0, NULL, B("echo"), "-e", "x");
    OUT("a\tb\nc\n", 0, NULL, B("echo"), "a\\tb\\nc");
    OUT("ab", 0, NULL, B("echo"), "ab\\cde", "f");
    OUT("A\\q\n", 0, NULL, B("echo"), "\\0101\\q");
    OUT("--\n", 0, NULL, B("echo"), "--");
}

static void printf_(void)
{
    OUT("hello\n", 0, NULL, B("printf"), "hello\\n");
    OUT("a=1 b=2\na=3 b=\n", 0, NULL, B("printf"), "a=%s b=%s\\n", "1", "2", "3");
    OUT("[  42][42  ][0042][+42][2a][052][2A]\n", 0, NULL, B("printf"),
        "[%4d][%-4d][%04d][%+d][%x][%#o][%X]\\n", "42", "42", "42", "42", "42", "42", "42");
    OUT("3.14 2.500000e+00 0.1\n", 0, NULL, B("printf"), "%.2f %e %g\\n", "3.14159", "2.5", "0.1");
    OUT("65 97\n", 0, NULL, B("printf"), "%d %d\\n", "'A", "\"a");
    OUT("255 8\n", 0, NULL, B("printf"), "%d %d\\n", "0xff", "010");
    OUT("[ab   ][  abc][ab]\n", 0, NULL, B("printf"), "[%-5s][%*s][%.2s]\\n", "ab", "5", "abc", "abcd");
    OUT("x\ty\n", 0, NULL, B("printf"), "%b\\n", "x\\ty");
    OUT("A", 0, NULL, B("printf"), "%b", "\\0101");
    OUT("one", 0, NULL, B("printf"), "%b%s", "one\\cthree", "two");
    OUT("%\n", 0, NULL, B("printf"), "%%\\n");
    OUT("x\n", 0, NULL, B("printf"), "%c\\n", "xyz");
    OUT("\101B\n", 0, NULL, B("printf"), "\\101%s\\n", "B");
    OUT("0\n", 0, NULL, B("printf"), "%d\\n");
    ERR("expected numeric value", 1, NULL, B("printf"), "%d\\n", "abc");
    ERR("not completely converted", 1, NULL, B("printf"), "%d\\n", "12abc");
    ERR("invalid conversion", 1, NULL, B("printf"), "%y");
    ERR("usage", 1, NULL, B("printf"));
    OUT("-5 18446744073709551611\n", 0, NULL, B("printf"), "%d %u\\n", "-5", "-5");
}

static void misc(void)
{
    OUT("", 0, NULL, B("true"));
    OUT("", 0, NULL, B("true"), "--help");
    OUT("", 1, NULL, B("false"));
    OUT("c\n", 0, NULL, B("basename"), "/a/b/c");
    OUT("c\n", 0, NULL, B("basename"), "/a/b/c//");
    OUT("/\n", 0, NULL, B("basename"), "///");
    OUT("file\n", 0, NULL, B("basename"), "dir/file.txt", ".txt");
    OUT("file.txt\n", 0, NULL, B("basename"), "file.txt", "file.txt");
    OUT("\n", 0, NULL, B("basename"), "");
    ERR("usage", 1, NULL, B("basename"));
    OUT("/a/b\n", 0, NULL, B("dirname"), "/a/b/c");
    OUT("/a\n", 0, NULL, B("dirname"), "/a//b//");
    OUT(".\n", 0, NULL, B("dirname"), "file");
    OUT("/\n", 0, NULL, B("dirname"), "/file");
    OUT("/\n", 0, NULL, B("dirname"), "/");
    OUT("//a\n", 0, NULL, B("dirname"), "//a//b");
    ERR("usage", 1, NULL, B("dirname"), "a", "b");
}

static void seq(void)
{
    OUT("1\n2\n3\n", 0, NULL, B("seq"), "3");
    OUT("", 0, NULL, B("seq"), "0");
    OUT("2\n4\n6\n", 0, NULL, B("seq"), "2", "2", "7");
    OUT("5\n4\n3\n", 0, NULL, B("seq"), "5", "-1", "3");
    OUT("-2\n-1\n0\n", 0, NULL, B("seq"), "-2", "0");
    OUT("0.0\n0.5\n1.0\n", 0, NULL, B("seq"), "0", "0.5", "1");
    OUT("1,2,3\n", 0, NULL, B("seq"), "-s", ",", "3");
    OUT("08\n09\n10\n", 0, NULL, B("seq"), "-w", "8", "10");
    OUT("1.00\n2.00\n", 0, NULL, B("seq"), "-f", "%.2f", "1", "2");
    OUT("0.1\n0.2\n0.3\n", 0, NULL, B("seq"), "0.1", "0.1", "0.3");
    ERR("invalid floating point", 1, NULL, B("seq"), "x");
    ERR("Zero increment", 1, NULL, B("seq"), "1", "0", "3");
    ERR("usage", 1, NULL, B("seq"));
}

static void yes(void)
{
    /* yes into a pipe closed after reading a bit: killed by SIGPIPE */
    int fds[2], st;
    char buf[64];
    pid_t pid;
    ssize_t n;

    prog_checks++;
    if (pipe(fds) < 0)
        return;
    pid = fork();
    if (pid == 0) {
        dup2(fds[1], 1);
        close(fds[0]);
        close(fds[1]);
        execl(B("yes"), "yes", "ab", "c", (char *) NULL);
        _exit(127);
    }
    close(fds[1]);
    n = read(fds[0], buf, 10);
    close(fds[0]);
    waitpid(pid, &st, 0);
    if (n != 10 || memcmp(buf, "ab c\nab c\n", 10) != 0 || !WIFSIGNALED(st) || WTERMSIG(st) != SIGPIPE) {
        prog_failed++;
        printf("FAIL yes: n=%ld status=%#x\n", (long) n, st);
    }
}

static void sleep_(void)
{
    struct timespec a, b;
    long ms;

    clock_gettime(CLOCK_MONOTONIC, &a);
    OUT("", 0, NULL, B("sleep"), "0.3");
    clock_gettime(CLOCK_MONOTONIC, &b);
    ms = (b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000;
    CHECK(ms >= 290 && ms < 2000, "sleep 0.3 took %ld ms", ms);
    OUT("", 0, NULL, B("sleep"), "0", "0.01s");
    ERR("invalid time interval", 1, NULL, B("sleep"), "abc");
    ERR("usage", 1, NULL, B("sleep"));
}

int main(void)
{
    echo();
    printf_();
    misc();
    seq();
    yes();
    sleep_();
    return prog_done("basic");
}
