/* id, whoami, logname, tty, nproc, printenv, env, pwd, date, test, [ */

#include "cut.h"
#include <time.h>

static void ids(void)
{
    OUT("0\n", 0, NULL, B("id"), "-u");
    OUT("0\n", 0, NULL, B("id"), "-g");
    OUT("root\n", 0, NULL, B("id"), "-un");
    OUT("root\n", 0, NULL, B("id"), "-gn");
    OUT("0\n", 0, NULL, B("id"), "-ur");
    OUT("0\n", 0, NULL, B("id"), "-G");
    OUT("root\n", 0, NULL, B("id"), "-Gn");
    OUT("uid=0(root) gid=0(root) groups=0(root)\n", 0, NULL, B("id"));
    OUT("uid=0(root) gid=0(root) groups=0(root),10(wheel)\n", 0, NULL, B("id"), "root");
    OUT("nobody\n", 0, NULL, B("id"), "-un", "nobody");
    ERR("no such user", 1, NULL, B("id"), "nosuchuser");
    ERR("usage", 1, NULL, B("id"), "-u", "-g");
    ERR("usage", 1, NULL, B("id"), "-n");
    OUT("root\n", 0, NULL, B("whoami"));
    /* LOGNAME is only believed if it is true */
    OUT("root\n", 0, NULL, B("env"), "LOGNAME=nobody", B("logname"));
    OUT("not a tty\n", 1, NULL, B("tty"));
    OUT("", 1, NULL, B("tty"), "-s");
    ERR("usage", 2, NULL, B("tty"), "-x");
    OUT("1\n", 0, NULL, B("nproc"));
    OUT("1\n", 0, NULL, B("nproc"), "--all");
}

static void env(void)
{
    char *s;
    int st;

    OUT("A=1\nB=2\n", 0, NULL, B("env"), "-i", "A=1", "B=2", B("printenv"));
    OUT("A=1\n", 0, NULL, B("env"), "-", "A=1");
    OUT("2\n", 0, NULL, B("env"), "-i", "A=1", "B=2", B("printenv"), "B");
    OUT("1\n", 1, NULL, B("env"), "-i", "A=1", B("printenv"), "A", "C");
    OUT("B=2\n", 0, NULL, B("env"), "-i", "A=1", "B=2", B("env"), "-u", "A");
    OUT("x y\n", 0, NULL, B("env"), B("echo"), "x", "y");
    OUT("/bin\n", 0, NULL, B("env"), "-i", "PATH=/bin", "printenv", "PATH");
    ERR("No such file", 127, NULL, B("env"), "/no/such/cmd");
    ERR(NULL, 126, NULL, B("env"), "/etc");
    ERR("usage", 125, NULL, B("env"), "-z");
    setenv("CUTEST", "hello", 1);
    OUT("hello\n", 0, NULL, B("printenv"), "CUTEST");
    s = RUN(&st, NULL, B("printenv"));
    CHECK(st == 0 && s && strstr(s, "CUTEST=hello\n"), "printenv all");
    free(s);
    OUT("", 1, NULL, B("printenv"), "NO_SUCH_VAR");
    unsetenv("CUTEST");
}

static void pwd(void)
{
    chdir("/tmp");
    unsetenv("PWD");
    OUT("/tmp\n", 0, NULL, B("pwd"));
    OUT("/tmp\n", 0, NULL, B("pwd"), "-P");
    setenv("PWD", "/tmp", 1);
    OUT("/tmp\n", 0, NULL, B("pwd"), "-L");
    setenv("PWD", "/bin", 1);
    OUT("/tmp\n", 0, NULL, B("pwd"));
    setenv("PWD", "/tmp/../tmp", 1);
    OUT("/tmp\n", 0, NULL, B("pwd"), "-L");
    chdir("/");
    OUT("/\n", 0, NULL, B("pwd"));
    unsetenv("PWD");
    ERR("usage", 1, NULL, B("pwd"), "-x");
}

static void date(void)
{
    char *s;
    int st;
    long t;

    OUT("1970-01-01\n", 0, NULL, B("date"), "-d", "@0", "+%Y-%m-%d");
    OUT("Fri Jan  2 00:00:00 UTC 1970\n", 0, NULL, B("date"), "-u", "-d", "@86400");
    OUT("1582979696\n", 0, NULL, B("date"), "-d", "2020-02-29 12:34:56", "+%s");
    OUT("1582934400\n", 0, NULL, B("date"), "-d", "2020-02-29", "+%s");
    OUT("Thu, 01 Jan 1970 00:00:00 +0000\n", 0, NULL, B("date"), "-R", "-d", "@0");
    OUT("1970-01-01\n", 0, NULL, B("date"), "-I", "-d", "@0");
    OUT("23:59 | 365\n", 0, NULL, B("date"), "-d", "@31535999", "+%H:%M | %j");
    OUT("\n", 0, NULL, B("date"), "+");
    s = RUN(&st, NULL, B("date"), "+%s");
    t = s ? atol(s) : 0;
    CHECK(st == 0 && labs(t - (long) time(NULL)) < 5, "date +%%s: %s", s);
    free(s);
    s = RUN(&st, NULL, B("date"));
    CHECK(st == 0 && s && strlen(s) == 29 && strstr(s, " UTC "), "date: [%s]", s);
    free(s);
    ERR("invalid date", 1, NULL, B("date"), "-d", "never");
    ERR("invalid date", 1, NULL, B("date"), "-d", "2020-13-01");
    ERR("usage", 1, NULL, B("date"), "-x");
}

#define T(status, ...) OUT("", status, NULL, B("test"), __VA_ARGS__)
#define BR(status, ...) OUT("", status, NULL, "/bin/[", __VA_ARGS__)

static void test(void)
{
    prog_write_file("/tmp/cuie", "");
    prog_write_file("/tmp/cuif", "x");
    OUT("", 1, NULL, B("test"));
    T(0, "a");
    T(1, "");
    T(0, "-n", "a");
    T(1, "-n", "");
    T(0, "-z", "");
    T(1, "-z", "a");
    T(0, "a", "=", "a");
    T(1, "a", "=", "b");
    T(0, "a", "!=", "b");
    T(0, "a", "<", "b");
    T(1, "a", ">", "b");
    T(0, "!", "");
    T(1, "!", "a");
    T(0, "!", "a", "=", "b");
    T(0, "(", "a", ")");
    T(1, "(", "", ")");
    T(0, "12", "-eq", "12");
    T(0, " 12 ", "-eq", "12");
    T(0, "-3", "-lt", "2");
    T(0, "5", "-ge", "5");
    T(1, "5", "-gt", "5");
    T(0, "4", "-ne", "5");
    T(0, "4", "-le", "5");
    T(0, "-d", "/tmp");
    T(1, "-d", "/tmp/cuif");
    T(0, "-f", "/tmp/cuif");
    T(0, "-e", "/tmp/cuie");
    T(1, "-e", "/tmp/nope");
    T(0, "-s", "/tmp/cuif");
    T(1, "-s", "/tmp/cuie");
    T(0, "-r", "/tmp/cuif");
    T(0, "-w", "/tmp/cuif");
    T(0, "-x", "/bin/ls");
    T(0, "-c", "/dev/null");
    T(1, "-t", "0");
    T(1, "-h", "/tmp/cuif");
    T(0, "/tmp/cuif", "-ef", "/tmp/cuif");
    T(0, "-n", "a", "-a", "-n", "b");
    T(1, "-n", "a", "-a", "-z", "b");
    T(0, "-z", "a", "-o", "-n", "b");
    T(0, "a", "-a", "b");
    T(1, "", "-o", "");
    T(0, "!", "(", "a", "=", "b", ")");
    T(0, "(", "a", "=", "a", ")", "-a", "(", "b", "!=", "c", ")");
    T(0, "-z", "", "-o", "x", "=", "y", "-a", "1", "-eq", "2");
    T(0, "=");
    T(0, "-n");
    T(0, "!", "!", "a");
    ERR("integer expression expected", 2, NULL, B("test"), "a", "-eq", "1");
    ERR("integer expression expected", 2, NULL, B("test"), "1", "-lt", "2x");
    ERR(NULL, 2, NULL, B("test"), "a", "b");
    ERR(NULL, 2, NULL, B("test"), "(", "a", "b", "c", "d");
    BR(0, "a", "]");
    BR(1, "a", "=", "b", "]");
    BR(1, "]");
    BR(0, "-f", "/tmp/cuif", "]");
    ERR("missing ']'", 2, NULL, "/bin/[", "a");
    ERR("missing ']'", 2, NULL, "/bin/[");
    unlink("/tmp/cuie");
    unlink("/tmp/cuif");
}

int main(void)
{
    ids();
    env();
    pwd();
    date();
    test();
    return prog_done("ids");
}
