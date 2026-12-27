/* Functions, recursion, local, return, positional parameters, shift, set, getopts */
#include "sht.h"

int main(void)
{
    SH("args: 3 a b c d\n3\n", "f() { echo \"args: $# $@\"; return 3; }; f a \"b c\" d; echo $?");
    SH("720\n", "fact() { if [ $1 -le 1 ]; then echo 1; else echo $(( $1 * $(fact $(( $1 - 1 ))) )); fi; }; fact 6");
    SH("55\n", "fib() { if [ $1 -lt 2 ]; then r=$1; return; fi; fib $(($1-1)); local a=$r; fib $(($1-2)); r=$((a+r)); }; fib 10; echo $r");
    SH("inner\nouter\n", "f() { local x=inner; echo $x; }; x=outer; f; echo $x");
    SH("a-b\n2\n0\n", "g() { echo \"$1-$2\"; shift; echo \"$#\"; }; g a b c; echo $#");
    SH("7\n", "t() { return 7; }; t; echo $?");
    SH("a\n9\n", "f() { for i in a b c; do [ $i = b ] && return 9; echo $i; done; }; f; echo $?");
    SH("1\n", "f() { return; }; false; f; echo $?");
    SH("in-f\n127\n", "f() { echo in-f; }; f; unset -f f; f 2>/dev/null; echo $?");
    SH("a  b c\n", "f() { echo \"$@\"; }; f \"a  b\" c");
    SH("2\n0\n", "f() { echo $#; }; f \"\" \"\"; f");
    SH("local: temp\nafter: []\n", "f() { echo \"local: $v\"; }; v=temp f; echo \"after: [$v]\"");
    SH("x y\nx y\n", "set -- x y; f() { echo $1 $2; }; f a b >/dev/null; echo $1 $2; echo \"$@\"");
    SH("new\n", "f() { echo old; }; f() { echo new; }; f");
    SH(SH_PATH "\n", "f() { echo $0; }; f");
    SH("brace\n", "f()\n{\n  echo brace\n}\nf");
    SH("sub\n", "f() ( echo sub ); f");
    SH("ok\n", "f() { [ \"$1\" = x ]; }; f x && echo ok");
    SH("10 11 9\n4 8\n", "set -- 1 2 3 4 5 6 7 8 9 10 11; echo ${10} ${11} $9; shift 3; echo $1 $#");
    SH("1\n", "set -- a; shift 2 2>/dev/null; echo $?");
    SH("c\n", "set -- a b c; shift $(($# - 1)); echo $1");
    SH("0\n", "set -- a b; set --; echo $#");
    SH("-x\n", "set -- -x; echo \"$1\"");

    /* getopts */
    SH("a \nb val\nc \nrest rest1 rest2\n",
       "gt() { OPTIND=1; while getopts ab:c o; do echo \"$o ${OPTARG-}\"; done; shift $((OPTIND-1)); echo \"rest $*\"; }; "
       "gt -a -b val -c rest1 rest2");
    SH("a \nb x\nrest \n",
       "gt() { OPTIND=1; while getopts ab:c o; do echo \"$o ${OPTARG-}\"; done; shift $((OPTIND-1)); echo \"rest $*\"; }; "
       "gt -ab x");
    SH("? z\n", "while getopts :a o -z; do echo \"$o $OPTARG\"; done");
    SH(": b\n", "while getopts :b: o -b; do echo \"$o $OPTARG\"; done");
    SH("a\n--\nfile\n", "set -- -a -- file; while getopts a o; do echo $o; done; shift $((OPTIND-2)); echo $1; shift; echo $1");
    return prog_done("sh/funcs");
}
