/* make: conditionals */
#include "mkt.h"

int main(void)
{
    mk_setup("mkcnd");
    mk_file("mf",
        "A = yes\n"
        "E =\n"
        "ifeq ($(A),yes)\n"
        "R1 = eq\n"
        "else\n"
        "R1 = ne\n"
        "endif\n"
        "ifneq ($(A), no)\n"
        "R2 = neq\n"
        "endif\n"
        "ifeq \"$(A)\" 'yes'\n"
        "R3 = quoted\n"
        "endif\n"
        "ifdef A\n"
        "R4 = def\n"
        "endif\n"
        "ifdef E\n"
        "R5 = bad\n"
        "else ifndef U\n"
        "R5 = undef\n"
        "else\n"
        "R5 = bad2\n"
        "endif\n"
        "ifeq ($(MODE),debug)\n"
        "  ifeq ($(A),yes)\n"
        "    R6 = debug-yes\n"
        "  else\n"
        "    R6 = debug-no\n"
        "  endif\n"
        "else ifeq ($(MODE),release)\n"
        "R6 = release\n"
        "else\n"
        "R6 = none\n"
        "endif\n"
        "ifeq ($(strip $(E)),)\n"
        "R7 = empty\n"
        "endif\n"
        "ifeq (,$(filter y,x y z))\n"
        "R8 = bad\n"
        "else\n"
        "R8 = found\n"
        "endif\n"
        "ifeq (0,1)\n"
        "define SKIPPED\n"
        "endif\n"
        "endef\n"
        "bad rule line without separator\n"
        "endif\n"
        "all:\n"
        "ifeq ($(A),yes)\n"
        "\t@echo recipe-yes\n"
        "else\n"
        "\t@echo recipe-no\n"
        "endif\n"
        "$(info $(R1) $(R2) $(R3) $(R4) $(R5) $(R6) $(R7) $(R8))\n");
    MAKE("eq neq quoted def undef none empty found\necho recipe-yes\n", 0, "-n", "-f", "mf");
    MAKE("eq neq quoted def undef debug-yes empty found\necho recipe-yes\n", 0, "-n", "-f", "mf", "MODE=debug");
    MAKE("ne neq  def undef debug-no empty found\necho recipe-no\n", 0, "-n", "-f", "mf", "MODE=debug", "A=other");
    MAKE("eq neq quoted def undef release empty found\necho recipe-yes\n", 0, "-n", "-f", "mf", "MODE=release");
    mk_file("bad1", "ifeq (a,a)\nX = 1\n");
    MAKE_ERR("missing 'endif'", 2, "-f", "bad1");
    mk_file("bad2", "endif\n");
    MAKE_ERR("extraneous 'endif'", 2, "-f", "bad2");
    mk_file("bad3", "ifeq (a,a)\nelse\nelse\nendif\n");
    MAKE_ERR("only one 'else'", 2, "-f", "bad3");
    return prog_done("cond");
}
