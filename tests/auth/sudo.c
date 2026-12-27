/* sudo: what /etc/sudoers allows, passwords and how long they last */

#include "auth.h"

#define SUDOERS "/etc/sudoers"

static char *saved;

static void restore(void)
{
    if (getpid() == main_pid) {
        put_file(SUDOERS, saved, 0440, 0, 0);
        remove_users();
    }
}

static void sudoers(const char *text)
{
    put_file(SUDOERS, text, 0440, 0, 0);
}

/* As a user without a terminal; the password, if any, on the standard input */
#define TINA(cmd) as_user(2001, cmd)
#define GINO(cmd) as_user(2002, cmd)

static int as_user(uid_t uid, const char *cmd)
{
    struct passwd *pw = getpwuid(uid);
    int st;
    pid_t p;

    fflush(NULL);
    p = fork();
    if (p == 0) {
        /* A session of its own: tickets are for each session */
        setsid();
        dup2(open("/dev/null", O_RDONLY), 0);
        CHECK(initgroups(pw->pw_name, pw->pw_gid) == 0 && setgid(pw->pw_gid) == 0 && setuid(uid) == 0);
        execl("/bin/sh", "sh", "-c", cmd, (char *) NULL);
        _exit(127);
    }
    CHECK(waitpid(p, &st, 0) == p);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
}

#define OK(who, cmd) CHECK(who(cmd) == 0)
#define NO(who, cmd) CHECK(who(cmd " 2>/dev/null") == 1)

static void test_rules(void)
{
    sudoers("# comment\n"
            "Defaults timestamp_timeout=0, env_keep+=\"KEPT\"\n"
            "tina ALL = (ALL) NOPASSWD: ALL, !/bin/cat /etc/shadow, !/bin/sh\n"
            "gino ALL = NOPASSWD: /bin/id, /bin/echo hello *, /usr/bin/, \\\n"
            "     /bin/true \"\", (tina) /bin/pwd   # the rest of the line\n");
    CHECK(sh("visudo -c > /dev/null") == 0);
    OK(TINA, "test $(sudo id -u) = 0 && test $(sudo -u gino id -un) = gino && test $(sudo -u '#2002' id -u) = 2002");
    OK(TINA, "test \"$(sudo -u gino id)\" = 'uid=2002(gino) gid=2002(gino) groups=2002(gino)'");
    NO(TINA, "sudo -n cat /etc/shadow");
    NO(TINA, "sudo -n sh");
    OK(TINA, "cd /etc && sudo cat ./passwd > /dev/null");
    /* Nobody has such an id */
    NO(TINA, "sudo -u '#-1' id");
    NO(TINA, "sudo -u '#4294967295' id");
    NO(TINA, "sudo -u nosuch id");
    /* Environment */
    OK(TINA, "test \"$(LD_X=1 KEPT=yes PATH=/tmp:/bin:/usr/bin sudo printenv KEPT PATH HOME USER SUDO_USER SUDO_UID LD_X | tr '\\n' ' ')\" "
             "= 'yes /bin:/usr/bin:/sbin:/usr/sbin /root root tina 2001 '");
    OK(TINA, "test \"$(sudo A=1 printenv A)\" = 1");
    NO(TINA, "sudo -n -i pwd");
    CHECK(TINA("sudo false") == 1 && TINA("sudo sh2 2>/dev/null") == 127);

    OK(GINO, "test $(sudo id -u) = 0 && sudo /bin/id -u > /dev/null");
    OK(GINO, "test \"$(sudo echo hello you all)\" = 'hello you all'");
    NO(GINO, "sudo -n echo bye");
    NO(GINO, "sudo -n -u tina id");
    OK(GINO, "sudo true");
    NO(GINO, "sudo -n true x");
    OK(GINO, "sudo -u tina pwd > /dev/null");
    NO(GINO, "sudo -n pwd");
    NO(GINO, "sudo -n A=1 id");
    NO(GINO, "sudo -n -s");
    /* A program with a name that is allowed, somewhere else */
    OK(GINO, "cp /bin/cat /tmp/id && chmod 755 /tmp/id");
    NO(GINO, "cd /tmp && sudo -n ./id /etc/shadow");
    CHECK(unlink("/tmp/id") == 0);
    CHECK(sh("sudo -n id > /dev/null") == 0);

    sudoers("%wheel ALL = (ALL) NOPASSWD: ALL\ntina otherhost = !ALL\n#2002 ALL = NOPASSWD: /bin/id\n");
    OK(TINA, "test $(sudo -i pwd) = /root && test $(sudo -s id -u) = 0 && test $(sudo -u gino -i pwd) = /home/gino");
    OK(GINO, "sudo id > /dev/null");
    NO(GINO, "sudo -n true");
}

static void test_broken(void)
{
    static const char *const bad[] = {
        "tina ALL = NOPASSWD: ALL\ngarbage\n", "tina ALL = NOPASSWD: ALL\nUser_Alias X = a\n",
        "tina ALL = NOPASSWD: ls\n", "tina ALL NOPASSWD: ALL\n", "tina ALL = NOPASSWD:\n", "tina ALL = SETENV: ALL\n",
        "tina ALL = (root ALL\n", "tina ALL = NOPASSWD: ALL,\n", "Defaults nonsense=1\ntina ALL = NOPASSWD: ALL\n",
        "@include /etc/x\ntina ALL = NOPASSWD: ALL\n",
    };

    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        sudoers(bad[i]);
        CHECK(sh("visudo -c 2>/dev/null") == 1);
        NO(TINA, "sudo -n true");
    }
    /* Not if others can write it */
    put_file(SUDOERS, "tina ALL = NOPASSWD: ALL\n", 0664, 0, 0);
    NO(TINA, "sudo -n true");
    put_file(SUDOERS, "tina ALL = NOPASSWD: ALL\n", 0440, 2001, 0);
    NO(TINA, "sudo -n true");
    sudoers("tina ALL = NOPASSWD: ALL\n");
    OK(TINA, "sudo -n true");
}

static void test_passwords(void)
{
    struct term t;

    sudoers("Defaults timestamp_timeout=15, passwd_tries=2\n%wheel ALL = (ALL) ALL\n");
    CHECK(TINA("sudo -n true 2>/dev/null") == 1);
    OK(TINA, "echo tina-pw1 | sudo -S true");
    NO(TINA, "echo wrong | sudo -S true");
    /* Good for the session, until it's forgotten */
    OK(TINA, "echo tina-pw1 | sudo -S true && sudo -n true && (sudo -n true) && sudo -k && ! sudo -n true 2>/dev/null");
    CHECK(TINA("sudo -n true 2>/dev/null") == 1);
    OK(TINA, "echo tina-pw1 | sudo -S -v && sudo -n -l > /dev/null");
    /* Not in the sudoers: also with the right password */
    NO(GINO, "echo gino-pw2 | sudo -S true");
    CHECK(sh("grep -q 'gino on ? *: NOT ALLOWED as root: /bin/true' /var/log/auth.log || "
             "grep -q 'gino.*NOT ALLOWED as root: /bin/true' /var/log/auth.log") == 0);

    /* On a terminal */
    TERM_START(&t, 2001, "sh", "-c", "sudo id -u; sudo id -un");
    EXPECT(&t, "[sudo] password for tina: ");
    say(&t, "wrong\n");
    EXPECT(&t, "try again");
    EXPECT(&t, "[sudo] password for tina: ");
    say(&t, "wrong again\n");
    EXPECT(&t, "no correct password");
    say(&t, "\003");
    term_end(&t);
    TERM_START(&t, 2001, "sh", "-c", "sudo id -u; sudo id -un; sudo -u gino id -un; sudo stty -a | tr ' ' '\\n' | grep -x echo");
    EXPECT(&t, "[sudo] password for tina: ");
    say(&t, "tina-pwXY\177\1771\n");
    EXPECT(&t, "\r\n0\r\nroot\r\ngino\r\necho\r\n");
    CHECK(term_end(&t) == 0);
    /* The password was never shown */
    CHECK(strstr(t.buf, "tina-") == NULL);
    /* ^C gives up */
    TERM_START(&t, 2001, "sudo", "id");
    EXPECT(&t, "tina: ");
    say(&t, "\003");
    CHECK(term_end(&t) == 1 && strstr(t.buf, "uid=") == NULL);

    /* Without a password there is nothing to prove */
    CHECK(sh("passwd -d tina 2>/dev/null") == 0);
    NO(TINA, "echo | sudo -S true");
    CHECK(sh("passwd -l tina > /dev/null") == 0);
    NO(TINA, "echo | sudo -S true");
}

int main(void)
{
    char buf[4096];
    int fd = open(SUDOERS, O_RDONLY);
    ssize_t n = read(fd, buf, sizeof(buf) - 1);

    CHECK(n > 0);
    buf[n] = '\0';
    close(fd);
    saved = strdup(buf);
    make_users();
    atexit(restore);
    test_rules();
    test_broken();
    test_passwords();
    return 0;
}
