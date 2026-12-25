/* make: dependency order, up-to-date detection from mtimes (utime), -q, -t, -B */
#include "mkt.h"

int main(void)
{
    mk_setup("mkupd");
    mk_file("a.c", "a\n");
    mk_file("b.h", "b\n");
    mk_file("a.o", "o\n");
    mk_file("mf",
        "a.o: a.c b.h\n\t@echo build a.o newer: $?\n"
        "order: z y x\n\t@echo order\n"
        "x: w\n\t@echo x\ny:\n\t@echo y\nz: w\n\t@echo z\nw:\n\t@echo w\n"
        ".PHONY: order x y z w\n");
    /* order: prerequisites left to right, depth first, each once */
    MAKE("echo w\necho z\necho y\necho x\necho order\n", 0, "-n", "-f", "mf", "order");
    if (mk_age("a.c", -100) < 0 || mk_age("b.h", -100) < 0 || mk_age("a.o", -50) < 0) {
        printf("SKIP: utime() not effective, no timestamp checks\n");
        return prog_done("uptodate");
    }
    MAKE("make: 'a.o' is up to date.\n", 0, "-f", "mf", "a.o");
    MAKE("", 0, "-q", "-f", "mf", "a.o");
    MAKE("", 0, "-s", "-f", "mf", "a.o");
    MAKE("echo build a.o newer: a.c b.h\n", 0, "-n", "-B", "-f", "mf", "a.o");
    /* b.h newer than a.o: rebuild, $? lists only b.h */
    mk_age("b.h", -10);
    MAKE("echo build a.o newer: b.h\n", 0, "-n", "-f", "mf", "a.o");
    MAKE("", 1, "-q", "-f", "mf", "a.o");
    /* -o: treat a file as old */
    MAKE("make: 'a.o' is up to date.\n", 0, "-o", "b.h", "-f", "mf", "a.o");
    /* -t touches instead of running the recipe (no shell needed) */
    MAKE("touch a.o\n", 0, "-t", "-f", "mf", "a.o");
    MAKE("", 0, "-q", "-f", "mf", "a.o");
    /* -t creates missing targets */
    mk_rm("new.o");
    mk_file("mf2", "new.o: a.c\n\t@echo never\n");
    MAKE("touch new.o\n", 0, "-t", "-f", "mf2");
    prog_checks++;
    if (!mk_exists("new.o")) {
        prog_failed++;
        printf("FAIL: make -t did not create new.o\n");
    }
    /* A missing prerequisite with no rule */
    mk_file("mf3", "t: missing.h\n\t@echo t\n");
    MAKE("", 2, "-f", "mf3");
    /* Nothing to be done for a target without a recipe */
    mk_file("mf4", "all: a.c\n");
    MAKE("make: Nothing to be done for 'all'.\n", 0, "-f", "mf4");
    return prog_done("uptodate");
}
