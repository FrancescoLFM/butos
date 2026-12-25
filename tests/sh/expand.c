/* Parameter expansion, special parameters, command substitution, tilde */
#include "sht.h"

int main(void)
{
    /* ${...} forms */
    SH("empty unset set\n", "x=; echo ${x:-empty} ${x-unset} ${y-unset} ${x:+set} ${HOME:+set}");
    SH("assigned assigned\n", "echo ${z:=assigned} $z");
    SH("kept\n", "z=kept; echo ${z:=other}");
    SH("st=2\n", "(echo ${q:?boom}) 2>/dev/null; echo st=$?");
    SHS("", 2, "echo ${q:?}; echo not-reached");
    SH("set\n", "x=; echo ${x+set}");
    SH("[]\n", "x=; echo [${x:+set}]");
    SH("cabc c abca a 6\n", "x=abcabc; echo ${x#*b} ${x##*b} ${x%b*} ${x%%b*} ${#x}");
    SH("b b\n", "x='a*b'; echo ${x#a\\*} \"${x#\"a*\"}\"");
    SH("hello.tar hello tar.gz gz 12\n", "v=hello.tar.gz; echo ${v%.*} ${v%%.*} ${v#*.} ${v##*.} ${#v}");
    SH("tool /usr/local/bin\n", "p=/usr/local/bin/tool; echo ${p##*/} ${p%/*}");
    SH("0\n", "echo ${#unset_v}");
    SH("3 3\n", "set -- a bb ccc; echo ${#} ${#3}");
    SH("valx valx\n", "v=val; echo \"${v}x\" \"$v\"x");
    SH("cmd-default\n", "echo ${unset_v:-$(echo cmd-default)}");
    SH("defaulted\n", "unset x; : ${x=defaulted}; echo $x");
    SH("[a b]\n", "x='a b'; echo \"[${x:-z}]\"");

    /* special parameters */
    SH("3 a b c\n", "set -- a b c; echo $# $@");
    SH("k l\n", "set -- 1 2 3 4 5 6 7 8 9 k l; echo ${10} ${11}");
    SH("0\n1\n", "true; echo $?; false; echo $?");
    SH("ok\n", "[ \"$$\" -gt 0 ] && echo ok");
    SH("ok\n", "[ \"$(sh -c 'echo $PPID')\" = $$ ] && echo ok");
    EXPECT_OUT("name x y\n", 0, NULL, SH_PATH, "-c", "echo $0 $1 $2", "name", "x", "y");
    SH("ok\n", "case $- in *x*) echo bad;; *) echo ok;; esac");
    SH("ok\n", "set -f; case $- in *f*) echo ok;; esac");

    /* "$@" and "$*" */
    SH("[a b]\n[c]\n[]\n", "set -- 'a b' c ''; printf '[%s]\\n' \"$@\"");
    SH("[a]\n[b]\n[c]\n", "set -- 'a b' c ''; printf '[%s]\\n' $@");
    SH("[a b c ]\n", "set -- 'a b' c ''; printf '[%s]\\n' \"$*\"");
    SH("[x]\n<>\n", "set --; printf '[%s]\\n' \"$@\" x; printf '<%s>\\n' \"$*\"");
    SH("a b-c d\n", "set -- 'a b' 'c d'; IFS=-; echo \"$*\"");
    SH("[xa]\n[by]\n", "set -- a b; printf '[%s]\\n' \"x$@y\"");
    SH("2\n", "f() { echo $#; }; set -- '' ''; f \"$@\"");
    SH("0\n", "f() { echo $#; }; set --; f \"$@\"");

    /* command substitution */
    SH("a b\na\nb\n", "echo $(echo a; echo b); echo \"$(echo a; echo b)\"");
    SH("deep\n", "echo $(echo $(echo $(echo deep)))");
    SH("inner quotes\n", "echo \"$(echo \"inner quotes\")\"");
    SH("[x]\n", "x=$(printf 'x\\n\\n\\n'); echo \"[$x]\"");
    SH("nested\n", "echo `echo \\`echo nested\\``");
    SH("inside\n", "echo $( case x in x) echo inside;; esac )");
    SH("paren\n", "echo $(case a in (a) echo paren;; esac)");
    SH(")\n", "echo $(echo ')')");
    SH("single)paren\n", "x=$(echo 'single)paren'); echo \"$x\"");
    SH("heredoc in subst\n", "var=$(read -r l <<EOF\nheredoc in subst\nEOF\necho \"$l\"); echo \"$var\"");
    SH("1\n", "x=$(false); echo $?");
    SH("5\n", "x=$( (exit 5) ); echo $?");
    SH("7\n", "echo $(( $(echo 3) + 4 ))");

    /* tilde */
    SH("/root /root/x ~\n", "HOME=/root; echo ~ ~/x \"~\"");
    SH("/root:/root\n", "HOME=/root; x=~:~; echo $x");

    /* eval and indirect */
    SH("z\n", "x=y; y=z; eval echo \\$$x");
    SH("evaled 2 42\n", "eval 'echo evaled $((1+1))' $(e='x=42'; eval $e; echo $x)");
    return prog_done("sh/expand");
}
