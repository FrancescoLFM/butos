/* make: running recipes: prefixes, -s, .SILENT, .IGNORE, recursion with $(MAKE), shell recipes */
#include "mkt.h"

static void expect_run(int line, char *const argv[], int status, const char *a, const char *b)
{
    struct prog_result r;

    prog_checks++;
    if (prog_run(argv, NULL, &r) < 0) {
        prog_failed++;
        printf("FAIL line %d: can't run make\n", line);
        return;
    }
    if (r.status != status || (a && strstr(r.out, a) == NULL) || (b && strstr(r.out, b) == NULL)) {
        prog_failed++;
        printf("FAIL line %d: status %d\n  stdout: [%s]\n  stderr: [%s]\n", line, r.status, r.out, r.err);
    }
    prog_free(&r);
}

int main(void)
{
    char host[256], exp[512];

    mk_setup("mkrcp");
    mkdir(mk_path("sub"), 0755);
    mk_rm("touched");
    mk_file("mf",
        "all:\n\t@$(MAKE) -s -t -f mf touched\n\t/bin/hostname -s\n"
        "touched:\n\t/bin/kill abc\n"
        "rec:\n\t@$(MAKE) -C sub -f smf V=$(V)\n"
        "quiet:\n\t/bin/sync\n"
        ".PHONY: all rec quiet\n");
    mk_file("sub/smf", "all:\n\t@/bin/uname -s\n$(info sub V=$(V) LEVEL=$(MAKELEVEL) [$(MAKEFLAGS)])\n");
    gethostname(host, sizeof(host));
    host[strcspn(host, ".")] = '\0';
    snprintf(exp, sizeof(exp), "/bin/hostname -s\n%s\n", host);
    MAKE(exp, 0, "-f", "mf");
    prog_checks++;
    if (!mk_exists("touched")) {
        prog_failed++;
        printf("FAIL: the nested make -t did not run\n");
    }
    MAKE("/bin/sync\n", 0, "-f", "mf", "quiet");
    MAKE("", 0, "-s", "-f", "mf", "quiet");
    {
        char *const argv[] = {"/usr/bin/make", "-C", mk_dir, "--no-print-directory", "-f", "mf", "rec", "V=7", NULL};

        expect_run(__LINE__, argv, 0, "sub V=7 LEVEL=1 [", "-- V=7]\n");
    }
    /* -n still runs $(MAKE) lines, which inherit -n */
    {
        char *const argv[] = {"/usr/bin/make", "-C", mk_dir, "--no-print-directory", "-n", "-f", "mf", "rec", NULL};

        expect_run(__LINE__, argv, 0, "/bin/uname -s\n", "LEVEL=1 [n");
    }
    mk_file("sil", ".SILENT:\nall:\n\t/bin/sync\n\t+/bin/sync\n");
    MAKE("", 0, "-f", "sil");
    mk_file("ignf", ".IGNORE:\nall:\n\t/bin/kill abc\n\t/bin/sync\n");
    MAKE("/bin/kill abc\n/bin/sync\n", 0, "-f", "ignf");
    if (!have_sh()) {
        printf("SKIP: shell recipes without /bin/sh\n");
        return prog_done("recipes");
    }
    mk_file("sh",
        "all:\n"
        "\t@echo one; echo two\n"
        "\t@if [ -n \"$(X)\" ]; then echo X=$(X); fi\n"
        "\t@echo a \\\n"
        "\t  b\n"
        "\t@echo $$((1+2)) > out.txt; cat out.txt\n"
        "export EXP = exported\n"
        "env:\n\t@echo $$EXP\n"
        "one:\n\t@V=kept; \\\n\techo $$V\n");
    MAKE("one\ntwo\nX=1\na b\n3\n", 0, "-f", "sh", "X=1");
    MAKE("exported\n", 0, "-f", "sh", "env");
    MAKE("kept\n", 0, "-f", "sh", "one");
    mk_file("shf", "all:\n\t@exit 3\n");
    MAKE_ERR("Error 3", 2, "-f", "shf");
    return prog_done("recipes");
}
