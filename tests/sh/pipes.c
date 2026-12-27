/* Pipelines, exit status, ! && ||, concurrency */
#include "sht.h"

int main(void)
{
    SH("1\n0\n0\n1\n", "true | false; echo $?; false | true; echo $?; ! false; echo $?; ! true; echo $?");
    SH("and1\nor1\n", "true && echo and1; false && echo and2; false || echo or1; true || echo or2");
    SH("[a][b]\n", "echo a b | { read x y; echo \"[$x][$y]\"; }");
    SH("[one][two three]\n", "printf 'one two three\\n' | { read a b; echo \"[$a][$b]\"; }");
    SH("b a\nd c\n", "printf 'a b\\nc d\\n' | while read x y; do echo \"$y $x\"; done");
    SH("sub a\n", "echo a | (read v; echo \"sub $v\")");
    SH("x\ny\n", "echo x | { while read l; do echo $l; done; echo y; }");
    SH("3\n", "echo 1 | { read a; echo $((a + 2)); } | { read b; echo $b; }");
    /* the reader stops early: the writer must die of SIGPIPE, not hang */
    SH("yyy\n", "yes() { while :; do echo y; done; }; yes | { read a; read b; read c; echo $a$b$c; }");
    /* both sides run at the same time: a pipe buffer is far smaller than the data */
    SH("20000\n",
       "{ i=0; while [ $i -lt 20000 ]; do echo $i; i=$((i+1)); done; } | "
       "{ n=0; while read l; do n=$((n+1)); done; echo $n; }");
    SH("ok\n", "echo a | { read x; [ \"$x\" = a ] && echo ok; }");
    SH("2\n", "{ echo a; exit 2; } | { read x; exit 2; }; echo $?");
    SH("0\n", "set -o pipefail; true | true; echo $?");
    SH("3\n", "set -o pipefail; (exit 3) | true; echo $?");
    SH("negated\n", "if ! [ 1 = 2 ]; then echo negated; fi");
    SH("1\n", "! true | true; echo $?");
    SH("a\nb\n", "echo a |\n{ read x; echo $x; echo b; }");
    SH("ok\n", "false ||\n echo ok");
    SH("1 2\n", "x=1; echo $x | { read y; x=2; echo $y $x; }");
    return prog_done("sh/pipes");
}
