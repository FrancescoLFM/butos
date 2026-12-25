/* make: macro definitions, expansion and precedence (via $(info) and -n) */
#include "mkt.h"

int main(void)
{
    mk_setup("mkmac");
    mk_file("mf",
        "A = one\n"
        "B = $(A) two\n"
        "C := $(B) three\n"
        "A = uno\n"
        "D ?= dflt\n"
        "D ?= other\n"
        "E = e1\n"
        "E += e2\n"
        "F := f1\n"
        "F += $(A)\n"
        "G ::= posix\n"
        "SRC = a.c b.c dir/c.c\n"
        "N = A\n"
        "X = $(SRC:.c=.o) ${SRC:%.c=%.d} $($(N)) $N$$\n"
        "long = first \\\n"
        "       second\n"
        "empty =\n"
        "sp = $(empty) $(empty)\n"
        "define multi\n"
        "l1\n"
        "l2\n"
        "endef\n"
        "$(info B=$(B)|C=$(C)|D=$(D)|E=$(E)|F=$(F)|G=$(G))\n"
        "$(info X=$(X))\n"
        "$(info long=$(long)|sp=[$(sp)]|multi=$(multi))\n"
        "$(info CMD=$(CMD)|ENV=$(ENVV)|origin=$(origin CMD) $(origin ENVV) $(origin A) $(origin CC) $(origin nope))\n"
        "ENVV = file\n"
        "$(info ENV2=$(ENVV))\n"
        "override OV = forced\n"
        "$(info OV=$(OV))\n"
        "all: ; @:\n"
        "# comment \\# not ended\n");
    setenv("ENVV", "fromenv", 1);
    MAKE("B=uno two|C=one two three|D=dflt|E=e1 e2|F=f1 uno|G=posix\n"
         "X=a.o b.o dir/c.o a.d b.d dir/c.d uno A$\n"
         "long=first second|sp=[ ]|multi=l1\nl2\n"
         "CMD=|ENV=fromenv|origin=undefined environment file default undefined\n"
         "ENV2=file\n"
         "OV=forced\n", 0, "-s", "-f", "mf");
    MAKE("B=uno two|C=one two three|D=dflt|E=e1 e2|F=f1 uno|G=posix\n"
         "X=a.o b.o dir/c.o a.d b.d dir/c.d uno A$\n"
         "long=first second|sp=[ ]|multi=l1\nl2\n"
         "CMD=cmd|ENV=fromenv|origin=command line environment override file default undefined\n"
         "ENV2=fromenv\n"
         "OV=forced\n", 0, "-s", "-e", "-f", "mf", "CMD=cmd", "OV=cmdline");
    /* command line beats file assignments, but not override */
    mk_file("mf2", "V = file\nV += more\nall:\n\t@echo V=$(V) W=$(W)\n");
    MAKE("echo V=cmd W=w\n", 0, "-n", "-f", "mf2", "V=cmd", "W=w");
    MAKE("echo V=file more W=\n", 0, "-n", "-f", "mf2");
    /* recipe macros are expanded when the rule runs: the last value wins */
    mk_file("mf3", "all:\n\t@echo $(LATE) $$HOME $(MAKELEVEL)\nLATE = late\n");
    MAKE("echo late $HOME 0\n", 0, "-n", "-f", "mf3");
    /* MAKEFLAGS carries the flags and command line macros */
    mk_file("mf4", "$(info [$(MAKEFLAGS)])\nall: ; @:\n");
    MAKE("[ks -- X=1]\n", 0, "-k", "-s", "-f", "mf4", "X=1");
    return prog_done("macros");
}
