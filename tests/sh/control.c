/* if/while/until/for/case, break/continue, subshells and groups */
#include "sht.h"

int main(void)
{
    SH("2\n", "if false; then echo 1; elif true; then echo 2; else echo 3; fi");
    SH("3\n", "if false; then echo 1; elif false; then echo 2; else echo 3; fi");
    SH("st=0\n", "if false; then :; fi; echo st=$?");
    SH("multi-line\n", "x=1\nif [ $x = 1 ]\nthen\n  echo multi-line\nfi");
    SH("w0\nw1\nw2\n", "i=0; while [ $i -lt 3 ]; do echo w$i; i=$((i+1)); done");
    SH("u0\nu1\n", "i=0; until [ $i -ge 2 ]; do echo u$i; i=$((i+1)); done");
    SH("st=0\n", "while false; do :; done; echo st=$?");
    SH("1\n2\n4\n5\n", "i=0; while [ $i -lt 5 ]; do i=$((i+1)); [ $i = 3 ] && continue; echo $i; done");
    SH("1000\n", "i=0; while :; do i=$((i+1)); [ $i -ge 1000 ] && break; done; echo $i");
    SH("1a\n2a\n3a\n", "for i in 1 2 3; do for j in a b; do [ $j = b ] && continue 2; echo $i$j; done; done");
    SH("1a\n1b\n", "for i in 1 2 3; do for j in a b; do [ $i = 2 ] && break 2; echo $i$j; done; done");
    SH("x\ny\n", "set -- x y; for a; do echo $a; done");
    SH("x\ny\n", "set -- x y; for a\ndo\n  echo $a\ndone");
    SH("1\n2\n", "for i in 1 2\ndo\n  echo $i\ndone");
    SH("", "for i in; do echo never; done");
    SH("c\n", "for i in a b c; do :; done; echo $i");

    SH("m1\nm2\nm3\n", "case abc in a*c) echo m1;; esac; case x in y|x) echo m2;; esac; case '*' in \\*) echo m3;; esac");
    SH("b\nc\n", "case b in a) echo a;& b) echo b;& c) echo c;; d) echo d;; esac");
    SH("q\nq2\nyes\n", "case \"x y\" in \"x y\") echo q;; esac; case ab in \"a\"*) echo q2;; esac; "
                      "case a in \"*\") echo no;; *) echo yes;; esac");
    SH("star\n", "x=foo; case $x in f*) echo star;; esac");
    SH("A\nB\n", "set -- -a -b; for o; do case $o in -a) echo A;; -b) echo B;; esac; done");
    SH("digit\n", "case 5 in [0-9]) echo digit;; *) echo other;; esac");
    SH("none\n", "case z in a) echo a;; esac; echo none");
    SH("multi\n", "case x in\n  x)\n    echo multi\n    ;;\nesac");
    SH("st=0\n", "false; case x in y) ;; esac; echo st=$?");

    SH("sub\nouter\n", "x=outer; (x=sub; echo $x); echo $x");
    SH("1\n", "x=1; (x=2); echo $x");
    SH("/tmp\n/\n", "cd /; (cd /tmp; pwd); pwd");
    SH("grouped\n", "x=0; { x=grouped; }; echo $x");
    SH("ok\n", "{ echo grouped; } > /dev/null; echo ok");
    SH("4\n", "(exit 4); echo $?");
    SH("in-sub\nsub-exit\nout\n", "(trap 'echo sub-exit' EXIT; echo in-sub); echo out");
    return prog_done("sh/control");
}
