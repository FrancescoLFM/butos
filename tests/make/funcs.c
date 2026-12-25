/* make: GNU functions */
#include "mkt.h"

int main(void)
{
    mk_setup("mkfun");
    mk_file("w1.c", "");
    mk_file("w2.c", "");
    mk_file("w3.h", "");
    mk_file("mf",
        "L = b.c a.c sub/d.c e.h\n"
        "$(info 1 $(subst .c,.o,$(L))|$(patsubst %.c,%.o,$(L))|$(strip   a   b  ))\n"
        "$(info 2 $(filter %.c,$(L))|$(filter-out %.c,$(L))|$(sort $(L) a.c)|$(findstring sub,$(L)))\n"
        "$(info 3 $(word 2,$(L))|$(wordlist 2,3,$(L))|$(words $(L))|$(firstword $(L))|$(lastword $(L)))\n"
        "$(info 4 $(dir $(L))|$(notdir $(L))|$(suffix $(L))|$(basename $(L)))\n"
        "$(info 5 $(addprefix obj/,a b)|$(addsuffix .o,a b)|$(join a b,1 2))\n"
        "$(info 6 $(sort $(wildcard *.c))|$(wildcard *.none)|$(notdir $(wildcard /tmp/mkfun/*.h)))\n"
        "$(info 7 $(if x,yes,no)|$(if ,yes,no)|$(if ,yes)|$(or ,,c)|$(and a,b)|$(and a,))\n"
        "$(info 8 $(foreach f,a b c,[$(f)])|$(foreach f,,x))\n"
        "pair = $(2)-$(1)\n"
        "rev = $(if $(1),$(call rev,$(wordlist 2,$(words $(1)),$(1))) $(firstword $(1)))\n"
        "$(info 9 $(call pair,a,b)|$(strip $(call rev,1 2 3))|$(call pair,x))\n"
        "V = $$(X)\n"
        "$(info 10 $(value V)|$(flavor V)|$(flavor U)|$(origin V))\n"
        "define RULE\n"
        "gen_$(1):\n"
        "\t@echo generated $(1)\n"
        "endef\n"
        "$(eval $(call RULE,one))\n"
        "$(foreach t,two three,$(eval $(call RULE,$(t))))\n"
        "$(info 11 $(abspath /a/b/../c/./d)|$(realpath /tmp/mkfun/w1.c))\n"
        "$(warning careful)\n"
        "all: gen_one gen_two gen_three\n");
    MAKE("1 b.o a.o sub/d.o e.h|b.o a.o sub/d.o e.h|a b\n"
         "2 b.c a.c sub/d.c|e.h|a.c b.c e.h sub/d.c|sub\n"
         "3 a.c|a.c sub/d.c|4|b.c|e.h\n"
         "4 ./ ./ sub/ ./|b.c a.c d.c e.h|.c .c .c .h|b a sub/d e\n"
         "5 obj/a obj/b|a.o b.o|a1 b2\n"
         "6 w1.c w2.c||w3.h\n"
         "7 yes|no||c|b|\n"
         "8 [a] [b] [c]|\n"
         "9 b-a|3 2 1|-x\n"
         "10 $$(X)|recursive|undefined|file\n"
         "11 /a/c/d|/tmp/mkfun/w1.c\n"
         "echo generated one\necho generated two\necho generated three\n", 0, "-n", "-f", "mf", "all");
    MAKE_ERR("mf:22: careful", 0, "-n", "-f", "mf");
    mk_file("mf2", "$(error stop here)\nall: ; @:\n");
    MAKE_ERR("mf2:1: *** stop here.  Stop.", 2, "-f", "mf2");
    if (have_sh()) {
        mk_file("mf3", "S := $(shell echo hello; echo world)\nT != echo bang\n$(info $(S)|$(T))\nall: ; @:\n");
        MAKE("hello world|bang\n", 0, "-s", "-f", "mf3");
    } else {
        printf("SKIP: $(shell) without /bin/sh\n");
    }
    return prog_done("funcs");
}
