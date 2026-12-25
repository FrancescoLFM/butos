/* Field splitting and pathname expansion */
#include "sht.h"

int main(void)
{
    SH("[a]\n[b]\n[c]\n[a  b   c]\n", "x='a  b   c'; printf '[%s]\\n' $x \"$x\"");
    SH("[a]\n[]\n[b]\n", "IFS=:; x='a::b:'; printf '[%s]\\n' $x");
    SH("[a]\n[b]\n", "x=' a : b '; IFS=' :'; printf '[%s]\\n' $x");
    SH("[]\n[b]\n", "IFS=:; x=':b'; printf '[%s]\\n' $x");
    SH("[a b]\n", "IFS=; x='a b'; for i in $x; do echo \"[$i]\"; done");
    SH("2\n", "A='1 2'; B=$A; set -- $B; echo $#");
    SH("[  lead] [ lead]\n", "v='  lead'; echo \"[${v}]\" [$v]");
    SH("x-y-z\n", "printf 'a:b:c\\n' >/dev/null; v='x y z'; IFS=' '; set -- $v; IFS=-; echo \"$*\"");
    SH("0\n", "e=''; set -- $e; echo $#");
    SH("1\n", "e=''; set -- \"$e\"; echo $#");

    /* globbing on data/glob: a.c b.c c.h .hid */
    SH("a.c b.c\n",
       "cd data/glob && echo *.c");
    SH("a.c b.c c.h\n", "cd data/glob && echo *");
    SH("c.h\n", "cd data/glob && echo ?.h");
    SH("a.c c.h\n", "cd data/glob && echo [ac].*");
    SH("b.c\n", "cd data/glob && echo [!ac].c");
    SH("*.x\n", "cd data/glob && echo *.x");
    SH("*.c\n", "cd data/glob && echo '*.c' && set -f && :");
    SH("*.c\n", "cd data/glob && set -f && echo *.c");
    SH("*.c\n", "cd data/glob && echo \"*.c\"");
    SH("a.c b.c\n", "cd data/glob && p='*.c'; echo $p");
    SH("data/glob/a.c\n", "echo data/glob/a*");
    SH("a.c\nb.c\nc.h\n", "cd data/glob && for f in *; do echo $f; done");
    SH("3\n", "cd data/glob && set -- *; echo $#");
    SH("hidden\n", "cd data/glob && case \"$(echo *)\" in *.hid*) echo shown;; *) echo hidden;; esac");
    return prog_done("sh/split");
}
