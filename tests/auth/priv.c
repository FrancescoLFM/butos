/* What only root may do, and what everybody still can */

#include "auth.h"
#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/socket.h>
#include <time.h>

static int bind_port(int type, int port)
{
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t) port) };
    int fd = socket(AF_INET, type, 0), r, e;

    CHECK(fd >= 0);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    r = bind(fd, (struct sockaddr *) &a, sizeof(a));
    e = errno;
    close(fd);
    errno = e;
    return r;
}

static void unprivileged(void)
{
    struct timespec now;
    struct ifreq ifr;
    int fd;

    FAILS(mount("none", "/tmp", "tmpfs", 0, NULL), EPERM);
    FAILS(umount("/proc"), EPERM);
    FAILS(reboot(RB_AUTOBOOT), EPERM);
    FAILS(sethostname("x", 1), EPERM);
    CHECK(clock_gettime(CLOCK_REALTIME, &now) == 0);
    FAILS(clock_settime(CLOCK_REALTIME, &now), EPERM);

    FAILS(socket(AF_INET, SOCK_RAW, IPPROTO_ICMP), EPERM);
    FAILS(bind_port(SOCK_STREAM, 80), EACCES);
    FAILS(bind_port(SOCK_DGRAM, 1023), EACCES);
    CHECK(bind_port(SOCK_STREAM, 1024) == 0 && bind_port(SOCK_DGRAM, 0) == 0);
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    memset(&ifr, 0, sizeof(ifr));
    strcpy(ifr.ifr_name, "lo");
    CHECK(ioctl(fd, SIOCGIFFLAGS, &ifr) == 0);
    FAILS(ioctl(fd, SIOCSIFFLAGS, &ifr), EPERM);
    CHECK(ioctl(fd, SIOCGIFMTU, &ifr) == 0);
    FAILS(ioctl(fd, SIOCSIFMTU, &ifr), EPERM);

    /* Devices */
    FAILS(open("/dev/hda", O_RDONLY), EACCES);
    FAILS(open("/dev/hda1", O_RDONLY), EACCES);
    FAILS(open("/dev/ttyS0", O_RDWR), EACCES);
    CHECK(open("/dev/null", O_RDWR) >= 0 && open("/dev/urandom", O_RDONLY) >= 0);
    FAILS(open("/etc/shadow", O_RDONLY), EACCES);
    FAILS(open("/etc/passwd", O_WRONLY), EACCES);
    CHECK(open("/etc/passwd", O_RDONLY) >= 0);
    FAILS(open("/var/log/auth.log", O_RDONLY), EACCES);
    FAILS(open("/run/x", O_WRONLY | O_CREAT, 0600), EACCES);
}

static void test_pty(void)
{
    int m, s;
    char name[32];
    struct stat st;

    /* A terminal belongs to whoever makes it */
    AS(1000, 1000, {
        CHECK(openpty(&m, &s, name, NULL, NULL) == 0);
        CHECK(fstat(s, &st) == 0 && st.st_uid == 1000 && st.st_gid == 5 && (st.st_mode & 07777) == 0620);
        FAILS(ioctl(s, TIOCVHANGUP), EPERM);
        FAILS(chown(name, 0, -1), EPERM);
        CHECK(chmod(name, 0600) == 0 && stat(name, &st) == 0 && (st.st_mode & 07777) == 0600);
    });
    CHECK(openpty(&m, &s, name, NULL, NULL) == 0);
    AS(1000, 1000, FAILS(open(name, O_RDWR), EACCES););
    CHECK(fchown(s, 1000, -1) == 0);
    AS(1000, 1000, CHECK(open(name, O_RDWR) >= 0););
    AS(1001, 1001, FAILS(open(name, O_RDONLY), EACCES););

    /* Revoking it: the old descriptor is dead, a new one works */
    CHECK(write(m, "secret\n", 7) == 7);
    CHECK(ioctl(s, TIOCVHANGUP) == 0);
    {
        char buf[32];
        int fresh;

        CHECK(read(s, buf, sizeof(buf)) == 0);
        FAILS(write(s, "x", 1), EIO);
        CHECK(isatty(s) == 0);
        fresh = open(name, O_RDWR | O_NOCTTY);
        CHECK(fresh >= 0 && isatty(fresh));
        CHECK(write(m, "new\n", 4) == 4);
        CHECK(read(s, buf, sizeof(buf)) == 0);
        CHECK(read(fresh, buf, sizeof(buf)) == 4 && !memcmp(buf, "new\n", 4));
        close(fresh);
    }
    /* Also for who is waiting */
    {
        int fresh = open(name, O_RDWR | O_NOCTTY), st2;
        pid_t p = fork();
        char c;

        if (p == 0)
            _exit(read(fresh, &c, 1) == 0 ? 0 : 1);
        usleep(200000);
        CHECK(ioctl(fresh, TIOCVHANGUP) == 0);
        CHECK(waitpid(p, &st2, 0) == p && st2 == 0);
        close(fresh);
    }
    close(s);
    close(m);
}

int main(void)
{
    struct stat st;

    CHECK(bind_port(SOCK_STREAM, 81) == 0);
    close(open("/var/log/auth.log", O_WRONLY | O_CREAT | O_APPEND, 0600));
    AS(1000, 1000, unprivileged(););
    test_pty();

    /* The image has what it needs */
    CHECK(stat("/etc/shadow", &st) == 0 && (st.st_mode & 07777) == 0600 && st.st_uid == 0);
    CHECK(stat("/root", &st) == 0 && (st.st_mode & 07777) == 0700);
    CHECK(stat("/usr/bin/sudo", &st) == 0 && (st.st_mode & 07777) == 04755 && st.st_uid == 0);
    CHECK(stat("/bin/su", &st) == 0 && (st.st_mode & 07777) == 04755);
    CHECK(stat("/bin/ls", &st) == 0 && (st.st_mode & 07777) == 0755);
    CHECK(stat("/etc/passwd", &st) == 0 && (st.st_mode & 07777) == 0644);
    CHECK(stat("/run", &st) == 0 && (st.st_mode & 07777) == 0755 && st.st_uid == 0);
    CHECK(stat("/tmp", &st) == 0 && (st.st_mode & 07777) == 01777);
    AS(1000, 1000, CHECK(sh("ping -c 1 127.0.0.1 > /dev/null") == 0););
    return 0;
}
