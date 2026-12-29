/* which, time, sync, clear, uptime, lscpu, lspci, loadkeys, power tools (dry run only) */
#include "systest.h"
#include <fcntl.h>
#include <sys/ioctl.h>
#include <butos/ioctl.h>

static void test_time(void)
{
    struct prog_result r;
    char *const ok[] = {"/bin/time", "/bin/sync", NULL};
    char *const fail[] = {"/bin/time", "-p", "/bin/kill", "abc", NULL};
    char *const none[] = {"/bin/time", "/bin/nonexistent", NULL};

    if (prog_run(ok, NULL, &r) == 0) {
        CHECK(r.status == 0 && strstr(r.err, "real ") && strstr(r.err, "\nuser ") && strstr(r.err, "\nsys "),
              "time: %d [%s]", r.status, r.err);
        prog_free(&r);
    }
    if (prog_run(fail, NULL, &r) == 0) {
        CHECK(r.status == 1 && strstr(r.err, "real "), "time -p failing: %d [%s]", r.status, r.err);
        prog_free(&r);
    }
    if (prog_run(none, NULL, &r) == 0) {
        CHECK(r.status == 127, "time missing command: %d", r.status);
        prog_free(&r);
    }
}

static void test_loadkeys(void)
{
    int fd = open("/dev/console", O_RDONLY);
    char cur[16] = "", exp[24];
    int st;
    char *out;

    if (fd < 0 || ioctl(fd, KDGETKEYMAP, cur) < 0) {
        printf("SKIP: loadkeys: no KDGETKEYMAP\n");
        if (fd >= 0)
            close(fd);
        return;
    }
    close(fd);
    snprintf(exp, sizeof(exp), "%s\n", cur);
    EXPECT_OUT(exp, 0, NULL, "/bin/loadkeys");
    out = RUN(&st, "/bin/loadkeys", "-l");
    CHECK(st == 0 && strstr(out, "us\n") != NULL && strstr(out, "it\n") != NULL, "loadkeys -l: [%s]", out);
    free(out);
    EXPECT_OUT("us\n", 0, NULL, "/bin/loadkeys", "us");
    EXPECT_OUT("", 0, NULL, "/bin/loadkeys", "-q", "it");
    EXPECT_OUT("it\n", 0, NULL, "/bin/loadkeys");
    EXPECT_OUT("", 1, NULL, "/bin/loadkeys", "xx");
    EXPECT_OUT("", 0, NULL, "/bin/loadkeys", "-q", cur);
}

int main(void)
{
    int st;
    char *out;

    setenv("PATH", "/bin:/usr/bin:/sbin", 1);
    EXPECT_OUT("/bin/kill\n", 0, NULL, "/bin/which", "kill");
    EXPECT_OUT("/sbin/reboot\n", 0, NULL, "/bin/which", "reboot");
    EXPECT_OUT("/bin/ps\n", 1, NULL, "/bin/which", "ps", "nonexistent");
    EXPECT_OUT("/bin/uname\n", 0, NULL, "/bin/which", "/bin/uname");
    test_time();
    EXPECT_OUT("", 0, NULL, "/bin/sync");
    EXPECT_OUT("\033[H\033[2J", 0, NULL, "/bin/clear");

    out = RUN(&st, "/bin/uptime");
    CHECK(st == 0 && strstr(out, " up ") != NULL && strstr(out, "load average: ") != NULL, "uptime: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/uptime", "-p");
    CHECK(st == 0 && strncmp(out, "up ", 3) == 0, "uptime -p: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/uptime", "-s");
    CHECK(st == 0 && strlen(out) == 20 && out[4] == '-', "uptime -s: [%s]", out);
    free(out);

    out = RUN(&st, "/bin/lscpu");
    CHECK(st == 0 && strncmp(out, "Architecture:", 13) == 0 && strstr(out, "Vendor ID:") != NULL &&
          strstr(out, "Flags:") != NULL, "lscpu: [%s]", out);
    free(out);
    out = RUN(&st, "/bin/lspci");
    CHECK(st == 0 && strncmp(out, "00:00.0 Host bridge: ", 21) == 0 && strstr(out, "ISA bridge: ") != NULL,
          "lspci: [%s]", out);
    free(out);
    /* The chipset of the virtual machine */
    EXPECT_OUT("00:00.0 0600: 8086:1237 (rev 02)\n", 0, NULL, "/bin/lspci", "-n", "-s", "0:0.0");
    EXPECT_OUT("", 0, NULL, "/bin/lspci", "-d", "ffff:");
    EXPECT_OUT("", 1, NULL, "/bin/lspci", "-s", "zz");
    out = RUN(&st, "/bin/lspci", "-v", "-d", "8086:100e");
    CHECK(st == 0 && strstr(out, "Ethernet controller: Intel") != NULL && strstr(out, "\tMemory at ") != NULL &&
          strstr(out, "\tIRQ ") != NULL, "lspci -v: [%s]", out);
    free(out);
    test_loadkeys();

    /* -w: do nothing; bad options: usage. Never reboot for real here. */
    EXPECT_OUT("", 0, NULL, "/sbin/reboot", "-w");
    EXPECT_OUT("", 0, NULL, "/sbin/poweroff", "-w");
    EXPECT_OUT("", 0, NULL, "/sbin/halt", "-w");
    EXPECT_OUT("", 2, NULL, "/sbin/reboot", "-z");
    EXPECT_OUT("", 2, NULL, "/sbin/shutdown", "-z");
    return prog_done("misc");
}
