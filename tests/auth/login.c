/* login, su and passwd on a terminal */

#include "auth.h"
#include <shadow.h>
#include <time.h>

static void put_back(void)
{
    if (getpid() == main_pid) {
        unlink("/etc/nologin");
        remove_users();
    }
}

/* telnetd and init give login a new session with its terminal */
static void test_login(void)
{
    struct term t;
    time_t start;

    TERM_START(&t, -1, "login");
    EXPECT(&t, "(pts/");
    EXPECT(&t, " login: ");
    say(&t, "nosuchuser\n");
    EXPECT(&t, "Password: ");
    say(&t, "whatever\n");
    EXPECT(&t, "Login incorrect");
    EXPECT(&t, " login: ");
    /* Root has no password in the image: that is only for the console */
    say(&t, "root\n");
    EXPECT(&t, "Password: ");
    say(&t, "\n");
    EXPECT(&t, "Login incorrect");
    EXPECT(&t, " login: ");
    say(&t, "tina\n");
    EXPECT(&t, "Password: ");
    say(&t, "tina-pw1\n");
    EXPECT(&t, "Welcome");
    EXPECT(&t, "tina@");
    say(&t, "stty -echo; id; pwd; echo \"$HOME $USER $LOGNAME $SHELL $PATH $0\"\n");
    EXPECT(&t, "uid=2001(tina) gid=2001(tina) groups=2001(tina),10(wheel)\r\n/home/tina\r\n"
               "/home/tina tina tina /bin/sh /bin:/usr/bin:/sbin:/usr/sbin -sh\r\n");
    say(&t, "ls -l $(tty) | cut -c1-32\n");
    EXPECT(&t, "crw--w---- 1 tina tty");
    say(&t, "echo $((6*7)); logname; ls -ld .\n");
    EXPECT(&t, "42\r\ntina\r\ndrwx------");
    say(&t, "exec login\n");
    EXPECT(&t, "only root");
    term_end(&t);

    /* Even with the right one */
    CHECK(sh("cp -p /etc/shadow /run/shadow.old && echo root:root-pw0 | chpasswd") == 0);
    TERM_START(&t, -1, "login", "root");
    EXPECT(&t, "Password: ");
    say(&t, "root-pw0\n");
    EXPECT(&t, "Login incorrect");
    kill(t.pid, SIGKILL);
    term_end(&t);
    /* While su takes it */
    TERM_START(&t, 2002, "su", "-", "-c", "id -u; pwd");
    EXPECT(&t, "Password: ");
    say(&t, "root-pw0\n");
    EXPECT(&t, "\r\n0\r\n/root\r\n");
    CHECK(term_end(&t) == 0);
    CHECK(sh("cp -p /run/shadow.old /etc/shadow && rm /run/shadow.old") == 0);

    /* The system is closing */
    put_file("/etc/nologin", "Closed for today\n", 0644, 0, 0);
    TERM_START(&t, -1, "login", "gino");
    EXPECT(&t, "Password: ");
    say(&t, "gino-pw2\n");
    EXPECT(&t, "Closed for today");
    CHECK(term_end(&t) == 1 && unlink("/etc/nologin") == 0);

    /* Trusted by the caller */
    TERM_START(&t, -1, "login", "-f", "gino");
    EXPECT(&t, "gino@");
    say(&t, "exit 7\n");
    CHECK(term_end(&t) == 7);

    /* A locked account takes as long as the others to say no */
    CHECK(sh("passwd -l gino > /dev/null") == 0);
    start = time(NULL);
    TERM_START(&t, -1, "login", "gino");
    EXPECT(&t, "Password: ");
    say(&t, "gino-pw2\n");
    EXPECT(&t, "Login incorrect");
    CHECK(time(NULL) - start >= 1);
    kill(t.pid, SIGKILL);
    term_end(&t);
    CHECK(sh("passwd -u gino > /dev/null") == 0);
}

/* What a program left behind by the previous user can do with the terminal: nothing */
static void test_left_behind(void)
{
    int m, s;
    char name[32], buf[16];
    struct term t;

    CHECK(openpty(&m, &s, name, NULL, NULL) == 0);
    fflush(NULL);
    t.fd = m;
    t.len = 0;
    t.pid = fork();
    if (t.pid == 0) {
        close(m);
        CHECK(login_tty(s) == 0);
        execlp("login", "login", (char *) NULL);
        _exit(127);
    }
    EXPECT(&t, " login: ");
    say(&t, "tina\n");
    EXPECT(&t, "Password: ");
    CHECK(read(s, buf, sizeof(buf)) == 0);
    FAILS(write(s, "x", 1), EIO);
    say(&t, "tina-pw1\n");
    EXPECT(&t, "tina@");
    CHECK(read(s, buf, sizeof(buf)) == 0);
    say(&t, "exit 0\n");
    close(s);
    CHECK(term_end(&t) == 0);
}

static void test_su(void)
{
    struct term t;

    CHECK(sh("test $(su gino -c 'id -un') = gino") == 0);
    CHECK(sh("test \"$(su - gino -c 'echo $HOME $PWD $USER $SECRET')\" = '/home/gino /home/gino gino'") == 0);
    CHECK(sh("cd /etc && test \"$(SECRET=x su gino -c 'echo $HOME $PWD $USER $SECRET')\" = '/home/gino /etc gino x'") == 0);
    CHECK(sh("su nosuch 2>/dev/null") == 1 && sh("su gino -c 'exit 9'") == 9);
    CHECK(sh("test \"$(su nobody)\" = 'This account is not available.'") == 0);
    CHECK(sh("test $(su -s /bin/sh nobody -c 'id -un') = nobody") == 0);

    TERM_START(&t, 2002, "su", "tina", "-c", "id -un; exit 3");
    EXPECT(&t, "Password: ");
    say(&t, "tina-pw1\n");
    EXPECT(&t, "\r\ntina\r\n");
    CHECK(term_end(&t) == 3);
    TERM_START(&t, 2002, "su", "tina");
    EXPECT(&t, "Password: ");
    say(&t, "gino-pw2\n");
    EXPECT(&t, "authentication failure");
    CHECK(term_end(&t) == 1);
    /* Root without a password isn't root for everybody */
    CHECK(sh("cp -p /etc/shadow /run/shadow.old && passwd -d root 2>/dev/null") == 0);
    TERM_START(&t, 2002, "su");
    EXPECT(&t, "root has no password");
    CHECK(term_end(&t) == 1);
    CHECK(sh("cp -p /run/shadow.old /etc/shadow && rm /run/shadow.old") == 0);
    /* No terminal, no password */
    AS(2002, 2002, setsid(); CHECK(sh("su tina -c id < /dev/null > /dev/null 2>&1") == 1););
}

static void test_passwd(void)
{
    struct term t;
    struct spwd *sp;
    char old[200];

    CHECK((sp = getspnam("gino")) != NULL);
    snprintf(old, sizeof(old), "%s", sp->sp_pwdp);
    TERM_START(&t, 2002, "passwd");
    EXPECT(&t, "Current password: ");
    say(&t, "wrong\n");
    EXPECT(&t, "wrong password");
    CHECK(term_end(&t) == 1);
    TERM_START(&t, 2002, "passwd");
    EXPECT(&t, "Current password: ");
    say(&t, "gino-pw2\n");
    EXPECT(&t, "New password: ");
    say(&t, "abc\n");
    EXPECT(&t, "too short");
    EXPECT(&t, "New password: ");
    say(&t, "gino-pw2\n");
    EXPECT(&t, "the same");
    EXPECT(&t, "New password: ");
    say(&t, "caff\303\250-lungo\303\271\177\n");
    EXPECT(&t, "Retype the new password: ");
    say(&t, "\025caff\303\250-lungo\n");
    EXPECT(&t, "Password changed");
    CHECK(term_end(&t) == 0);
    CHECK((sp = getspnam("gino")) != NULL && strcmp(sp->sp_pwdp, old) && !strncmp(sp->sp_pwdp, "$6$", 3));
    TERM_START(&t, 2001, "su", "gino", "-c", "id -un");
    EXPECT(&t, "Password: ");
    say(&t, "caff\303\250-lungo\n");
    EXPECT(&t, "gino\r\n");
    CHECK(term_end(&t) == 0);

    /* For root one is as good as another, and nothing old is asked */
    TERM_START(&t, -1, "passwd", "gino");
    EXPECT(&t, "New password: ");
    say(&t, "abc\n");
    EXPECT(&t, "too short");
    EXPECT(&t, "Retype the new password: ");
    say(&t, "abc\n");
    EXPECT(&t, "Password changed");
    CHECK(term_end(&t) == 0);

    /* A person's account, all of it */
    TERM_START(&t, -1, "adduser", "-u", "2003", "pina");
    EXPECT(&t, "New password: ");
    say(&t, "a-password-9\n");
    EXPECT(&t, "Retype the new password: ");
    say(&t, "a-password-9\n");
    EXPECT(&t, "User pina created");
    CHECK(term_end(&t) == 0);
    TERM_START(&t, -1, "login", "pina");
    EXPECT(&t, "Password: ");
    say(&t, "a-password-9\n");
    EXPECT(&t, "pina@");
    say(&t, "exit\n");
    CHECK(term_end(&t) == 0 && sh("userdel -r pina") == 0);
}

int main(int argc, char **argv)
{
    sh("userdel -r pina 2>/dev/null");
    make_users();
    atexit(put_back);
    (void) argc;
    (void) argv;
    test_su();
    test_passwd();
    CHECK(sh("echo gino:gino-pw2 | chpasswd") == 0);
    test_login();
    test_left_behind();
    return 0;
}
