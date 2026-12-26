/* Programs with the set-user-ID and set-group-ID bits. Runs copies of itself */

#include "auth.h"
#include <sys/mman.h>

#define DIR "/authset"

/* As a copy: prints who it is */
static int report(char **argv)
{
    uid_t r, e, s;
    gid_t gr, ge, gs;

    if (!strcmp(argv[1], "fds")) {
        /* The descriptors 0-2 were closed: they must be open now, on nothing important */
        int fd = open("/dev/null", O_RDONLY);

        return fd == 3 ? 0 : 1;
    }
    getresuid(&r, &e, &s);
    getresgid(&gr, &ge, &gs);
    printf("%d %d %d %d %d %d %s\n", (int) r, (int) e, (int) s, (int) gr, (int) ge, (int) gs,
           secure_getenv("SECRET") ? "env" : "secure");
    return 0;
}

/* What the copy prints when 1000:1000 runs it */
static void run(const char *path, const char *want)
{
    char out[128] = "";
    int p[2], st;
    pid_t pid;

    CHECK(pipe(p) == 0);
    pid = fork();
    if (pid == 0) {
        dup2(p[1], 1);
        CHECK(setgroups(0, NULL) == 0 && setgid(1000) == 0 && setuid(1000) == 0);
        setenv("SECRET", "x", 1);
        execl(path, path, "report", (char *) NULL);
        printf("errno %d\n", errno);
        fflush(stdout);
        _exit(0);
    }
    close(p[1]);
    CHECK(read(p[0], out, sizeof(out) - 1) > 0);
    close(p[0]);
    CHECK(waitpid(pid, &st, 0) == pid && st == 0);
    out[strcspn(out, "\n")] = '\0';
    if (strcmp(out, want)) {
        fprintf(stderr, "%s: [%s], expected [%s]\n", path, out, want);
        exit(1);
    }
}

int main(int argc, char **argv)
{
    pid_t p;
    int st;

    if (argc > 1)
        return report(argv);
    sh("rm -rf " DIR);
    CHECK(mkdir(DIR, 0755) == 0);
    copy_program("/proc/self/cwd/setid", DIR "/p", 0755, 0, 0);
    run(DIR "/p", "1000 1000 1000 1000 1000 1000 env");
    CHECK(chmod(DIR "/p", 04755) == 0);
    run(DIR "/p", "1000 0 0 1000 1000 1000 secure");
    CHECK(chmod(DIR "/p", 02755) == 0);
    run(DIR "/p", "1000 1000 1000 1000 0 0 secure");
    CHECK(chown(DIR "/p", 1500, 1600) == 0 && chmod(DIR "/p", 06711) == 0);
    run(DIR "/p", "1000 1500 1500 1000 1600 1600 secure");
    /* Without the execute bit of the group S_ISGID doesn't count */
    CHECK(chmod(DIR "/p", 02705) == 0);
    run(DIR "/p", "1000 1000 1000 1000 1000 1000 env");
    CHECK(chmod(DIR "/p", 04700) == 0);
    run(DIR "/p", "errno 13");

    /* Not in /tmp (nosuid) */
    copy_program("/proc/self/cwd/setid", "/tmp/setid.p", 06755, 0, 0);
    run("/tmp/setid.p", "1000 1000 1000 1000 1000 1000 env");
    unlink("/tmp/setid.p");

    /* Not for scripts */
    put_file(DIR "/s", "#!" DIR "/p\n", 06755, 0, 0);
    CHECK(chown(DIR "/p", 0, 0) == 0 && chmod(DIR "/p", 0755) == 0);
    run(DIR "/s", "1000 1000 1000 1000 1000 1000 env");

    /* Started without standard descriptors */
    CHECK(chmod(DIR "/p", 04755) == 0);
    p = fork();
    if (p == 0) {
        for (int i = 0; i < 64; i++)
            close(i);
        if (setuid(1000) < 0)
            _exit(9);
        execl(DIR "/p", "p", "fds", (char *) NULL);
        _exit(8);
    }
    CHECK(waitpid(p, &st, 0) == p && st == 0);

    /* The shell gives privileges back */
    copy_program("/bin/sh", DIR "/sh", 04755, 0, 0);
    AS(1000, 1000, CHECK(sh(DIR "/sh -c 'test $(id -u) = 1000'") == 0););
    CHECK(sh("rm -r " DIR) == 0);
    return 0;
}
