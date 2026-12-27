/* The account tools */

#include "auth.h"
#include <shadow.h>

static int has(const char *file, const char *line)
{
    FILE *f = fopen(file, "r");
    char buf[512];
    int found = 0;

    CHECK(f != NULL);
    while (!found && fgets(buf, sizeof(buf), f)) {
        buf[strcspn(buf, "\n")] = '\0';
        found = !strcmp(buf, line);
    }
    fclose(f);
    return found;
}

#define PW(line) CHECK(has("/etc/passwd", line))
#define GR(line) CHECK(has("/etc/group", line))
#define OK(cmd) CHECK(sh(cmd) == 0)
#define NO(cmd) CHECK(sh(cmd " 2>/dev/null") == 1)

static void leftovers(void)
{
    if (getpid() == main_pid)
        sh("for u in ua ub uc ud; do userdel -r $u; done 2>/dev/null; for g in ga gb gc; do groupdel $g; done 2>/dev/null");
}

int main(void)
{
    struct stat st, before, after;
    struct spwd *sp;

    main_pid = getpid();
    leftovers();
    atexit(leftovers);
    CHECK(stat("/etc/shadow", &before) == 0);

    OK("groupadd -g 2100 ga && groupadd gb");
    GR("ga:x:2100:");
    NO("groupadd ga");
    NO("groupadd -g 2100 gz");
    NO("groupadd Bad");
    NO("groupadd 'a:b'");
    NO("groupadd ''");
    NO("groupadd -g 60001 gz");

    OK("useradd -m -u 2101 -g ga -G gb,wheel -c 'User A' -s /bin/sh ua");
    PW("ua:x:2101:2100:User A:/home/ua:/bin/sh");
    OK("test \"$(id -Gn ua)\" = 'ga wheel gb'");
    CHECK(stat("/home/ua", &st) == 0 && (st.st_mode & 07777) == 0700 && st.st_uid == 2101 && st.st_gid == 2100);
    CHECK(stat("/home/ua/.profile", &st) == 0 && (st.st_mode & 07777) == 0644 && st.st_uid == 2101);
    CHECK((sp = getspnam("ua")) && !strcmp(sp->sp_pwdp, "!"));
    NO("useradd ua");
    NO("useradd -u 2101 ub");
    NO("useradd -g nogroupx ub");
    NO("useradd -G ga,nogroupx ub");
    NO("useradd -c 'a:b' ub");
    NO("useradd -d relative ub");
    NO("useradd 'ub\nroot::0:0:::'");
    CHECK(!getpwnam("ub"));

    /* A group with the same number and no home */
    OK("useradd -u 2102 ub");
    PW("ub:x:2102:2102::/home/ub:/bin/sh");
    GR("ub:x:2102:");
    CHECK(access("/home/ub", F_OK) < 0);
    OK("adduser -S -H uc");
    OK("test \"$(id -u uc)\" -lt 1000 && id uc > /dev/null");
    CHECK(!strcmp(getpwnam("uc")->pw_shell, "/sbin/nologin"));
    OK("test \"$(su uc -c true)\" = 'This account is not available.'");

    /* Membership */
    OK("adduser ub ga && addgroup ub gb");
    OK("test \"$(id -Gn ub)\" = 'ub ga gb'");
    NO("adduser ub ga");
    OK("deluser ub ga && delgroup ub gb");
    OK("test \"$(id -Gn ub)\" = ub");
    NO("deluser ub ga");
    OK("usermod -G ga,gb ub && usermod -a -G users ub && test \"$(id -Gn ub)\" = 'ub users ga gb'");
    OK("usermod -G gb ub && test \"$(id -Gn ub)\" = 'ub gb'");
    OK("usermod -G '' ub && test \"$(id -Gn ub)\" = ub");

    OK("usermod -c 'New name' -s /bin/sh -d /home/uz -g ga ub");
    PW("ub:x:2102:2100:New name:/home/uz:/bin/sh");
    NO("groupdel ga");
    OK("groupmod -n gc -g 2103 ga");
    GR("gc:x:2103:");
    PW("ub:x:2102:2103:New name:/home/uz:/bin/sh");
    NO("usermod -u 2101 ub");
    NO("usermod nosuch");
    OK("usermod -d /home/ub2 -m ua && test -f /home/ub2/.profile && test ! -e /home/ua");

    /* Passwords */
    OK("echo 'ub:first-one' | chpasswd");
    CHECK((sp = getspnam("ub")) && !strncmp(sp->sp_pwdp, "$6$", 3) && sp->sp_lstchg > 0);
    NO("printf 'ub:second\\nnosuch:x\\n' | chpasswd");
    OK("test \"$(passwd -S ub | cut -d' ' -f1-2)\" = 'ub P'");
    OK("usermod -L ub && test \"$(passwd -S ub | cut -d' ' -f1-2)\" = 'ub L'");
    OK("usermod -U ub && test \"$(passwd -S ub | cut -d' ' -f1-2)\" = 'ub P'");
    OK("passwd -l ub > /dev/null; passwd -u ub > /dev/null; test \"$(passwd -S ub | cut -d' ' -f1-2)\" = 'ub P'");
    OK("passwd -d ub 2>/dev/null; test \"$(passwd -S ub | cut -d' ' -f1-2)\" = 'ub NP'");
    /* Locked and never set: unlocking would open it */
    NO("usermod -U ua");
    NO("passwd -u ua");

    /* Not for users */
    AS(2101, 2100, NO("useradd ud"); NO("passwd -l ub"); NO("passwd ub"); NO("passwd -d ua"); NO("passwd -S ub");
       NO("deluser ub"); NO("echo ub:x | chpasswd"););

    /* A deleted user leaves nothing to the next one with its name */
    OK("userdel ub");
    CHECK(!getpwnam("ub") && !getspnam("ub"));
    OK("useradd -m -u 2102 ub && test \"$(passwd -S ub | cut -d' ' -f2)\" = L");
    OK("ln -s /etc /tmp/etclnk; userdel -r ub; rm /tmp/etclnk; test ! -e /home/ub");
    NO("userdel ub");
    NO("userdel root");
    /* Only a directory of the user is removed */
    OK("useradd -d /etc ud && userdel -r ud 2>/dev/null; test -f /etc/passwd");

    CHECK(stat("/etc/shadow", &after) == 0 && (after.st_mode & 07777) == 0600 && after.st_uid == 0);
    CHECK(stat("/etc/passwd", &after) == 0 && (after.st_mode & 07777) == 0644);
    CHECK(access("/etc/passwd.new", F_OK) < 0 && access("/run/passwd.lock", F_OK) < 0);
    return 0;
}
