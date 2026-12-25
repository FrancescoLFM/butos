/* make: include, -include, default makefile names, -f, -C, MAKEFILE_LIST, -p */
#include "mkt.h"

static void expect_run(int line, char *const argv[], const char *input, int status, const char *a, const char *b)
{
    struct prog_result r;

    prog_checks++;
    if (prog_run(argv, input, &r) < 0) {
        prog_failed++;
        printf("FAIL line %d: can't run make\n", line);
        return;
    }
    if (r.status != status || (a && strstr(r.out, a) == NULL) || (b && strstr(r.out, b) == NULL)) {
        prog_failed++;
        printf("FAIL line %d: status %d\n  stdout: [%.400s]\n  stderr: [%s]\n", line, r.status, r.out, r.err);
    }
    prog_free(&r);
}

int main(void)
{
    mk_setup("mkinc");
    mkdir(mk_path("sub"), 0755);
    mk_file("common.mk", "COMMON = shared\nhelper: ; @echo helper\n");
    mk_file("sub/inner.mk", "INNER = inner\n");
    mk_file("mf",
        "include common.mk sub/inner.mk\n"
        "-include missing.mk\n"
        "sinclude missing2.mk\n"
        "include = not-a-directive\n"
        "$(info $(COMMON) $(INNER) $(include) [$(strip $(MAKEFILE_LIST))])\n"
        "all: helper\n");
    MAKE("shared inner not-a-directive [mf common.mk sub/inner.mk]\necho helper\n", 0, "-n", "-f", "mf");
    mk_file("bad", "include nothere.mk\nall: ; @:\n");
    MAKE_ERR("nothere.mk: No such file or directory", 2, "-f", "bad");
    /* -I directories */
    mk_file("inc2", "include inner.mk\n$(info $(INNER))\nall: ; @:\n");
    MAKE("inner\n", 0, "-s", "-I", "sub", "-f", "inc2");
    /* several -f files are read in order */
    mk_file("p1", "X = 1\nfirst: ; @echo first $(X)\n");
    mk_file("p2", "X = 2\nsecond: ; @echo second $(X)\n");
    MAKE("echo first 2\n", 0, "-n", "-f", "p1", "-f", "p2");
    MAKE("echo second 2\n", 0, "-n", "-fp1", "-f", "p2", "second");
    /* default makefile lookup */
    mk_file("makefile", "all: ; @echo from makefile\n");
    MAKE("echo from makefile\n", 0, "-n");
    mk_rm("makefile");
    mk_file("Makefile", "all: ; @echo from Makefile\n");
    MAKE("echo from Makefile\n", 0, "-n");
    mk_rm("Makefile");
    MAKE_ERR("No targets specified and no makefile found", 2, "-n");
    /* -f - reads standard input */
    {
        char *const argv[] = {"/usr/bin/make", "-n", "-f", "-", NULL};

        expect_run(__LINE__, argv, "all:\n\t@echo stdin\n", 0, "echo stdin\n", NULL);
    }
    /* -C prints the directory unless --no-print-directory */
    {
        char *const argv[] = {"/usr/bin/make", "-C", mk_dir, "-n", "-f", "p1", NULL};

        expect_run(__LINE__, argv, NULL, 0, "Entering directory '/tmp/mkinc'", "echo first 1\n");
    }
    /* CURDIR, -p prints the database */
    mk_file("cur", "$(info $(CURDIR))\nall: ; @:\n");
    MAKE("/tmp/mkinc\n", 0, "-s", "-f", "cur");
    {
        char *const argv[] = {"/usr/bin/make", "-C", mk_dir, "-s", "-n", "-p", "-f", "p1", NULL};

        expect_run(__LINE__, argv, NULL, 0, "X = 1", "first:");
    }
    return prog_done("include");
}
