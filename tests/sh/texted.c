/* The editor's self-checks (buffer editing, search, cut/paste, save/load) */
#include "sht.h"

int main(void)
{
    EXPECT_OUT("texted self-test: ok\n", 0, NULL, "/usr/bin/texted", "--self-test");
    EXPECT_OUT("", 1, NULL, "/usr/bin/edit", "/tmp/x");     /* not a terminal: refuses */
    return prog_done("sh/texted");
}
