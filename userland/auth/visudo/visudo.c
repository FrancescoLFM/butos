/*
 * visudo: edit /etc/sudoers, installing it only if sudo can read it
 * visudo -c [-f file]: only check it
 */

#include <err.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "auth.h"

#define TMP PATH_SUDOERS ".tmp"

static int check(const char *path)
{
    struct sudoers s;
    FILE *f = fopen(path, "re");
    int errors;

    if (!f)
        err(1, "%s", path);
    errors = sudoers_parse(&s, f, path, stderr);
    fclose(f);
    return errors;
}

static void copy_file(void)
{
    FILE *in = fopen(PATH_SUDOERS, "re"), *out;
    int fd = open(TMP, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600), c;

    if (fd < 0)
        err(1, "%s (is somebody else editing?)", TMP);
    out = fdopen(fd, "w");
    while (in && (c = getc(in)) != EOF)
        putc(c, out);
    if (in)
        fclose(in);
    if (fclose(out) == EOF) {
        unlink(TMP);
        err(1, "%s", TMP);
    }
}

static int edit(void)
{
    const char *editor = getenv("EDITOR");
    char cmd[512];
    int status;
    pid_t pid;

    snprintf(cmd, sizeof cmd, "%s " TMP, editor && *editor ? editor : "texted");
    pid = fork();
    if (pid == 0) {
        execl("/bin/sh", "sh", "-c", cmd, (char *) NULL);
        _exit(127);
    }
    signal(SIGINT, SIG_IGN);
    signal(SIGQUIT, SIG_IGN);
    return pid < 0 || waitpid(pid, &status, 0) < 0 || status ? -1 : 0;
}

int main(int argc, char *argv[])
{
    const char *file = PATH_SUDOERS;
    int c, only_check = 0;
    char answer[16];

    while ((c = getopt(argc, argv, "cf:")) != -1) {
        if (c == 'c')
            only_check = 1;
        else if (c == 'f')
            file = optarg;
        else {
            fprintf(stderr, "usage: visudo [-c [-f file]]\n");
            return 1;
        }
    }
    if (only_check) {
        if (check(file))
            return 1;
        printf("%s: parsed OK\n", file);
        return 0;
    }
    if (getuid() != 0)
        errx(1, "only root can do that");
    copy_file();
    for (;;) {
        if (edit() < 0) {
            unlink(TMP);
            errx(1, "the editor failed: %s unchanged", PATH_SUDOERS);
        }
        if (!check(TMP))
            break;
        fprintf(stderr, "What now? (e)dit again, e(x)it without saving: ");
        if (!fgets(answer, sizeof answer, stdin) || *answer == 'x') {
            unlink(TMP);
            errx(1, "%s unchanged", PATH_SUDOERS);
        }
    }
    if (chown(TMP, 0, 0) < 0 || chmod(TMP, 0440) < 0 || rename(TMP, PATH_SUDOERS) < 0) {
        unlink(TMP);
        err(1, "%s", PATH_SUDOERS);
    }
    return 0;
}
