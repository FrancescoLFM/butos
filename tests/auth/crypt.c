/* crypt(), and the readers of the user database with damaged files */

#include "auth.h"
#include <crypt.h>
#include <shadow.h>

/* The cases of Ulrich Drepper's specification, hashed with OpenSSL */
static const struct {
    const char *setting, *key, *hash;
} vectors[] = {
    { "$5$saltstring", "Hello world!",
      "$5$saltstring$5B8vYYiY.CVt1RlTTf8KbXBH3hsxY/GNooZaBBGWEc5" },
    { "$5$rounds=10000$saltstringsaltstring", "Hello world!",
      "$5$rounds=10000$saltstringsaltst$3xv.VbSHBb41AL9AvLeujZkZRBAwqFMz2.opqey6IcA" },
    { "$5$rounds=10$roundstoolow", "the minimum number is still observed",
      "$5$rounds=1000$roundstoolow$yfvwcWrQ8l/K0DAWyuPMDNHpIVlTQebY9l/gL972bIC" },
    { "$6$saltstring", "Hello world!",
      "$6$saltstring$svn8UoSVapNtMuq1ukKS4tPQd8iKwSMHWjl/O817G3uBnIFNjnQJuesI68u4OTLiBFdcbYEdFCoEOfaS35inz1" },
    { "$6$rounds=10000$saltstringsaltstring", "Hello world!",
      "$6$rounds=10000$saltstringsaltst$OW1/O6BYHV6BcXZu8QVeXbDWra3Oeqh0sbHbbMCVNSnCM/UrjmM0Dp8vOuZeHBy/YTBmSK6H9qs/y3RnOaw5v." },
    { "$6$rounds=1400$anotherlongsaltstring", "a very much longer text to encrypt.  This one even stretches over morethan one line.",
      "$6$rounds=1400$anotherlongsalts$POfYwTEok97VWcjxIiSOjiykti.o/pQs.wPvMxQ6Fm7I6IoYN3CmLs66x9t0oSwbtEW7o7UmJEiDwGqd8p4ur1" },
};

static void test_crypt(void)
{
    for (size_t i = 0; i < sizeof(vectors) / sizeof(vectors[0]); i++) {
        const char *h = crypt(vectors[i].key, vectors[i].setting);

        if (strcmp(h, vectors[i].hash)) {
            fprintf(stderr, "vector %d: [%s]\n", (int) i, h);
            exit(1);
        }
        /* A hash is its own setting */
        CHECK(!strcmp(crypt(vectors[i].key, vectors[i].hash), vectors[i].hash));
        CHECK(strcmp(crypt("other", vectors[i].hash), vectors[i].hash));
    }
    /* What isn't a hash never matches */
    CHECK(!strcmp(crypt("", ""), "*0") && !strcmp(crypt("x", "*0"), "*1") && !strcmp(crypt("x", "*1"), "*0"));
    CHECK(!strcmp(crypt("x", "!"), "*0") && !strcmp(crypt("x", "ab"), "*0") && !strcmp(crypt("x", "$1$a$"), "*0"));
    CHECK(!strcmp(crypt("x", "$6$rounds=x$a$"), "*0") && !strcmp(crypt("x", "$6$rounds=-1$a$"), "*0"));
}

static char *slurp(const char *path)
{
    static char buf[8192];
    int fd = open(path, O_RDONLY);
    ssize_t n = read(fd, buf, sizeof(buf) - 1);

    CHECK(fd >= 0 && n >= 0 && n < (ssize_t) sizeof(buf) - 1);
    buf[n] = '\0';
    close(fd);
    return strdup(buf);
}

static char *saved;

static void restore(void)
{
    if (getpid() == main_pid)
        put_file("/etc/passwd", saved, 0644, 0, 0);
}

static void test_passwd(void)
{
    static char text[8192], longline[700];

    main_pid = getpid();
    saved = slurp("/etc/passwd");
    atexit(restore);
    memset(longline, 'a', sizeof(longline) - 1);
    /* The tail of a line that is too long must not count as a line of its own */
    memcpy(longline + 511, "evil:x:0:0:", 11);
    snprintf(text, sizeof(text), "%sbroken\nempty:x::0::/:\nneg:x:-1:0::/:\nword:x:zero:0::/:\nbig:x:4294967295:0::/:\n"
             "huge:x:99999999999:0::/:\nshort:x:7:7\n%s:/:/bin/sh\n:x:0:0::/:\n#c:x:9:9::/:\nlast:x:1500:1501:L:/l:", saved, longline);
    put_file("/etc/passwd", text, 0644, 0, 0);
    CHECK(!getpwnam("broken") && !getpwnam("empty") && !getpwnam("neg") && !getpwnam("word") && !getpwnam("big"));
    CHECK(!getpwnam("huge") && !getpwnam("short") && !getpwnam("evil") && !getpwnam("") && !getpwnam("#c"));
    CHECK(getpwnam("last") && getpwnam("last")->pw_gid == 1501 && !strcmp(getpwuid(1500)->pw_shell, "/bin/sh"));
    CHECK(!strcmp(getpwuid(0)->pw_name, "root"));
}

static void test_shadow(void)
{
    struct spwd *sp = sgetspent("joe:$6$x$y:19000:0:99999:7:::\n");
    char *buf = NULL;
    size_t n;
    FILE *f;

    CHECK(sp && !strcmp(sp->sp_namp, "joe") && !strcmp(sp->sp_pwdp, "$6$x$y") && sp->sp_lstchg == 19000);
    CHECK(sp->sp_min == 0 && sp->sp_max == 99999 && sp->sp_warn == 7 && sp->sp_inact == -1 && sp->sp_expire == -1);
    f = open_memstream(&buf, &n);
    CHECK(f && putspent(sp, f) == 0 && fclose(f) == 0);
    CHECK(!strcmp(buf, "joe:$6$x$y:19000:0:99999:7:::\n"));
    CHECK(!sgetspent("nocolon") && !sgetspent(""));
    CHECK((sp = getspnam("root")) != NULL && getspnam("nosuchuser") == NULL);
    AS(1000, 1000, FAILS(getspnam("root") ? 0 : -1, EACCES););

    /* The lock */
    CHECK(lckpwdf() == 0);
    FAILS(lckpwdf(), EDEADLK);
    CHECK(sh("test -f /run/passwd.lock") == 0 && ulckpwdf() == 0);
    FAILS(ulckpwdf(), EINVAL);
    /* Left by somebody who died */
    put_file("/run/passwd.lock", "29999", 0600, 0, 0);
    CHECK(lckpwdf() == 0 && ulckpwdf() == 0);
}

int main(void)
{
    test_crypt();
    test_shadow();
    test_passwd();
    return 0;
}
