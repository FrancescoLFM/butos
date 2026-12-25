/* Builtins: echo, printf, read, test/[, trap, export, unset, alias, type, command, eval, umask */
#include "sht.h"

int main(void)
{
    /* echo and printf */
    SH("no-newline\n", "echo -n no-newline; echo");
    SH("a\tb\n", "echo -e 'a\\tb'");
    SH("a|    b|c    |42|007|ff|10|x|%\n", "printf '%s|%5s|%-5s|%d|%03d|%x|%o|%c|%%\\n' a b c 42 7 255 8 xyz");
    SH("a\nb\nc\n", "printf '%s\\n' a b c");
    SH("1 2\n3 4\n5 \n", "printf '%s %s\\n' 1 2 3 4 5");
    SH("a\tb\n", "printf '%b\\n' 'a\\tb'");
    SH("3.14 1.000000e+03\n", "printf '%.2f %e\\n' 3.14159 1000");
    SH("65\n", "printf '%d\\n' \"'A\"");
    SH("ff FF 0xff\n", "printf '%x %X %#x\\n' 255 255 255");
    SH("   ab|\n", "printf '%5.2s|\\n' abcdef");
    SH("no args |\n", "printf 'no args %s|\\n'");

    /* read */
    SH("a-b-c\n", "printf 'a:b:c\\n' | { IFS=: read x y z; echo $x-$y-$z; }");
    SH("back\\slash\n", "printf 'back\\\\slash\\n' | { read -r l; echo \"$l\"; }");
    SH("backslash\n", "printf 'back\\\\slash\\n' | { read l; echo \"$l\"; }");
    SH("[a b]\n", "echo '  a b  ' | { read l; echo \"[$l]\"; }");
    SH("[  a b  ]\n", "echo '  a b  ' | { IFS= read -r l; echo \"[$l]\"; }");
    SH("joined line\n", "printf 'joined \\\\\\nline\\n' | { read l; echo \"$l\"; }");
    SH("1 partial\n", "printf 'partial' | { read l; echo $? $l; }");
    SH("REPLY\n", "echo REPLY | { read; echo $REPLY; }");
    SH("[x][]\n", "echo x | { read a b; echo \"[$a][$b]\"; }");

    /* test / [ */
    SH("t1\nt2\nt3\nt4\n", "test 1 -eq 1 && echo t1; [ abc = abc ] && echo t2; [ -n \"\" ] || echo t3; [ ! -z x ] && echo t4");
    SH("t5\nt6\nt7\nt8\n", "[ 1 -lt 2 -a 3 -gt 2 ] && echo t5; [ \\( 1 -eq 2 \\) -o 1 -eq 1 ] && echo t6; "
                         "[ -d / ] && echo t7; [ -f /nonexist ] || echo t8");
    SH("1\n0\n1\n0\n0\n0\n", "[ \"\" ]; echo $?; [ x ]; echo $?; [ ]; echo $?; [ -e / ]; echo $?; "
                           "[ = = = ]; echo $?; [ ! = ! ]; echo $?");
    SH("numeric\nstring\n", "[ 2 -gt 10 ] || echo numeric; [ \"2\" \\> \"10\" ] && echo string");
    SH("0 1 0 1 0 1\n", "for t in '5 -ne 4' '5 -ne 5' '3 -le 3' '4 -le 3' '4 -ge 4' '3 -ge 4'; do "
                       "test $t; printf '%s ' $?; done | { read l; echo $l; }");
    SH("f d x s r w e\n", "f=/tmp/sht_f; echo data > $f; r=; [ -f $f ] && r=\"$r f\"; [ -d /tmp ] && r=\"$r d\"; "
                         "[ -x /bin/sh ] && r=\"$r x\"; [ -s $f ] && r=\"$r s\"; [ -r $f ] && r=\"$r r\"; "
                         "[ -w $f ] && r=\"$r w\"; [ -e $f ] && r=\"$r e\"; echo $r");
    SH("2\n", "[ 1 -eq; echo $?");
    SH("2\n", "[ a -eq 1 ] 2>/dev/null; echo $?");
    SH("2\n", "[ x 2>/dev/null; echo $?");
    SH("0\n", "[ -n x -a \\( -z '' -o x = y \\) ]; echo $?");
    SH("1\n", "[ ! -n x ]; echo $?");

    /* trap */
    SH("before\nexiting\n", "trap 'echo exiting' EXIT; echo before");
    SH("trapped\nafter\n", "trap 'echo trapped' USR1; kill -USR1 $$; echo after");
    SH("trap -- 'echo x' EXIT\n", "trap 'echo x' EXIT; trap; trap - EXIT");
    SH("alive\n", "trap '' TERM; kill -TERM $$; echo alive");
    SHS("", 3, "trap 'exit 3' USR1; kill -USR1 $$; echo not-here");
    SHS("st=5\n", 5, "trap 'echo st=$?' EXIT; (exit 5)");

    /* variables */
    SH("exported\n", "export E=exported; sh -c 'echo $E'");
    SH("[]\n", "N=notexp; sh -c 'echo \"[$N]\"'");
    SH("1 1\n", "readonly r=1; (r=2) 2>/dev/null; echo $r $?");
    SH("[unset]\n", "foo=bar; unset foo; echo \"[${foo-unset}]\"");
    SH("5\n", "x=5 sh -c 'echo $x'");
    SH("1\n", "v=1; v=2 true; echo $v");
    SH("2\n", "x=1; x=2 y=$x; echo $y");
    SH("ok\n", "set | { while read l; do case $l in HOME=*) echo ok;; esac; done; }");
    SH("export X='a b'\n", "export X='a b'; export -p | { while read l; do case $l in 'export X='*) echo \"$l\";; esac; done; }");

    /* alias, type, command, eval */
    SH("alias-hi\n", "alias hi='echo alias-hi'\nhi");
    SH("alias ll='ls -l'\n", "alias ll='ls -l'; alias ll");
    SH("1\n", "alias x=y; unalias x; alias x 2>/dev/null; echo $?");
    SH("cd\ntrue is a shell builtin\n", "command -v cd; type true");
    SH("/bin/sh\n", "command -v sh");
    SH("f is a shell function\n", "f() { :; }; type f");
    SH("if is a shell keyword\n", "type if");
    SH("builtin\n", "echo() { printf 'func\\n'; }; command echo builtin");
    SH("1\n", "command -v no_such_cmd_x; echo $?");
    SH("evaled 2\n42\n", "eval 'echo evaled $((1+1))'; e='x=42'; eval $e; echo $x");
    SH("0022\nu=rwx,g=rx,o=rx\n0077\n", "umask 022; umask; umask -S; umask go=; umask");
    SH("TERM\n15\n", "kill -l 15; kill -l TERM");
    SH("ok\n", "pwd >/dev/null && cd / && [ \"$(pwd)\" = / ] && [ \"$PWD\" = / ] && echo ok");
    SH("/tmp /\n", "cd / && cd /tmp && cd - >/dev/null && echo $OLDPWD $PWD");
    SH("0\n", "times >/dev/null; ulimit >/dev/null; hash; echo $?");
    return prog_done("sh/builtin");
}
