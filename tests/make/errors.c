/* make: errors and exit statuses (-k, -i, '-' prefix); commands run without a shell */
#include "mkt.h"

int main(void)
{
    mk_setup("mkerr");
    mk_file("sep", "all\n");
    MAKE_ERR("sep:1: *** missing separator.  Stop.", 2, "-f", "sep");
    mk_file("rec", "A = $(B)\nB = $(A)\nall: ; @echo $(A)\n");
    MAKE_ERR("Recursive variable 'A' references itself", 2, "-f", "rec");
    mk_file("unt", "X = $(foo\nall: ; @:\n$(info $(X))\n");
    MAKE_ERR("unterminated variable reference", 2, "-f", "unt");
    mk_file("norule", "all: nothere\n\t@echo all\n");
    MAKE_ERR("No rule to make target 'nothere', needed by 'all'.  Stop.", 2, "-f", "norule");
    MAKE_ERR("No rule to make target 'other'.  Stop.", 2, "-f", "norule", "other");
    MAKE_ERR("invalid option", 2, "-Z");
    MAKE_ERR("mfnone: No such file or directory", 2, "-f", "mfnone");
    /* A failing command: kill exits 1 on a bad pid */
    mk_file("fail",
        "all: bad good\n"
        "bad:\n\t/bin/kill abc\n\t/bin/sync\n"
        "good:\n\t/bin/sync\n"
        "ign:\n\t-/bin/kill abc\n\t/bin/sync\n"
        ".PHONY: all bad good ign\n");
    MAKE("/bin/kill abc\n", 2, "-f", "fail");
    MAKE_ERR("*** [fail:3: bad] Error 1", 2, "-f", "fail");
    /* -k: keep going with the other prerequisites */
    MAKE("/bin/kill abc\n/bin/sync\n", 2, "-k", "-f", "fail");
    MAKE_ERR("Target 'all' not remade because of errors.", 2, "-k", "-f", "fail");
    /* -i and '-' ignore errors */
    MAKE("/bin/kill abc\n/bin/sync\n/bin/sync\n", 0, "-i", "-f", "fail");
    MAKE("/bin/kill abc\n/bin/sync\n", 0, "-f", "fail", "ign");
    MAKE_ERR("[fail:8: ign] Error 1 (ignored)", 0, "-f", "fail", "ign");
    /* Command not found */
    mk_file("nf", "all:\n\t/bin/nonexistent_cmd\n");
    MAKE_ERR("Error 127", 2, "-f", "nf");
    return prog_done("errors");
}
