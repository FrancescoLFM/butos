/* make: inference (suffix and pattern) rules, static pattern and double colon rules, automatic macros */
#include "mkt.h"

int main(void)
{
    mk_setup("mkrul");
    mk_file("x.c", "int main(void) { return 0; }\n");
    mk_file("y.c", "\n");
    mk_file("z.in", "\n");
    mk_rm("x.o");
    mk_rm("y.o");
    mk_rm("prog");
    /* POSIX defaults: .c.o and .c with CC=cc CFLAGS=-O */
    mk_file("mf", "prog: x.o y.o\n\t$(CC) -o $@ $^\n");
    MAKE("cc -O  -c -o x.o x.c\ncc -O  -c -o y.o y.c\ncc -o prog x.o y.o\n", 0, "-n", "-f", "mf");
    MAKE("tcc -g  -c -o x.o x.c\ntcc -g  -c -o y.o y.c\ntcc -o prog x.o y.o\n", 0, "-n", "-f", "mf",
         "CC=tcc", "CFLAGS=-g");
    MAKE("cc -O   -o x x.c \n", 0, "-n", "-f", "mf", "x");
    /* -r: no built-in rules */
    MAKE(NULL, 2, "-n", "-r", "-f", "mf");
    /* User suffix rules and .SUFFIXES */
    mk_file("mf2",
        ".SUFFIXES: .in .out\n"
        ".in.out:\n\t@echo convert $< to $@ stem $*\n"
        "all: z.out\n");
    MAKE("echo convert z.in to z.out stem z\n", 0, "-n", "-f", "mf2");
    mk_file("mf3", ".SUFFIXES:\n.SUFFIXES: .in .out\n.in.out:\n\techo $<\nall: x.o z.out\n");
    MAKE(NULL, 2, "-n", "-f", "mf3");
    /* Pattern rules take precedence over suffix rules, automatic macros */
    mk_file("mf4",
        "OBJS = x.o y.o\n"
        "prog: $(OBJS) | odir\n"
        "\t@echo link $@ : $^ : $< : $? : $| : $(@D) $(@F) $(<D) $(<F) $(^F)\n"
        "%.o: %.c\n"
        "\t@echo compile $< $@ $* $(*F)\n"
        "odir: ; @echo mkdir\n"
        "sub/%.o: %.c\n"
        "\t@echo sub $@ $< $* $(@D)\n"
        ".PHONY: odir\n");
    MAKE("echo compile x.c x.o x x\necho compile y.c y.o y y\necho mkdir\n"
         "echo link prog : x.o y.o : x.o : x.o y.o : odir : . prog . x.o x.o y.o\n", 0, "-n", "-f", "mf4");
    MAKE("echo sub sub/x.o x.c x sub\n", 0, "-n", "-f", "mf4", "sub/x.o");
    /* Static pattern rules */
    mk_file("mf5", "OBJ = x.o y.o\nall: $(OBJ)\n$(OBJ): %.o: %.c\n\t@echo static $@ from $< stem $*\n");
    MAKE("echo static x.o from x.c stem x\necho static y.o from y.c stem y\n", 0, "-n", "-f", "mf5");
    /* Double colon rules run independently, multiple targets share a rule */
    mk_file("mf6", "dc:: ; @echo one\ndc:: ; @echo two\na b: ; @echo target $@\nall: a b dc\n");
    MAKE("echo target a\necho target b\necho one\necho two\n", 0, "-n", "-f", "mf6", "all");
    /* Target-specific and pattern-specific macros, inherited by prerequisites */
    mk_file("mf7",
        "V = global\n"
        "t1: V = t1\n"
        "t1: dep\n\t@echo t1 $(V)\n"
        "dep:\n\t@echo dep $(V) $(W)\n"
        "%.x: W = pat\n"
        "a.x:\n\t@echo a.x $(V) $(W)\n"
        "t2: V += more\n"
        "t2:\n\t@echo t2 $(V)\n"
        ".PHONY: t1 dep a.x t2\n");
    MAKE("echo dep t1 \necho t1 t1\necho a.x global pat\necho t2 global more\n", 0, "-n", "-f", "mf7",
         "t1", "a.x", "t2");
    /* .DEFAULT, chained pattern rules */
    mk_file("mf8", "all: none.q\n.DEFAULT:\n\t@echo default $@\n");
    MAKE("echo default none.q\n", 0, "-n", "-f", "mf8");
    mk_file("mf9", "%.mid: %.in\n\t@echo mid $@\n%.fin: %.mid\n\t@echo fin $@ from $<\n");
    MAKE("echo mid z.mid\necho fin z.fin from z.mid\n", 0, "-n", "-f", "mf9", "z.fin");
    return prog_done("rules");
}
