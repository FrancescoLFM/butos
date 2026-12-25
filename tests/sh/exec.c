/* Command search, exit status 126/127, scripts, sh options, set -e/-u/-x, background jobs */
#include "sht.h"

int main(void)
{
    SH("127\n", "nosuchcmd 2>/dev/null; echo $?");
    SH("127\n", "/no/such/path 2>/dev/null; echo $?");
    SH("126\n", "/tmp 2>/dev/null; echo $?");
    SH("126\n", "PATH=/; tmp 2>/dev/null; echo $?");
    SHS("", 3, "exit 3");
    SHS("", 5, "sh -c 'exit 5'");
    SH("5\n", "sh -c 'exit 5'; echo $?");
    SH("143\n", "sh -c 'kill $$'; echo $?");

    /* scripts: #! executed by the kernel, sh file args, sh -s, sourcing */
    SH("script: a b 2\n", "data/args.sh a b");
    SH("script: x 1\n", "sh data/args.sh x");
    SH("script: 0\n", "sh < data/args.sh");
    EXPECT_OUT("script: p q 2\n", 0, "echo script: \"$@\" $#\n", SH_PATH, "-s", "p", "q");
    SH("lib loaded 42\n", ". data/lib.sh; echo lib loaded $LIBVAR");
    SH("ret 4\n", ". data/lib.sh; libfn; echo ret $?");
    SH("sourced arg\n", ". data/srcarg.sh arg");
    SH("127\n", "sh data/no-such-script 2>/dev/null; echo $?");
    /* no #!: run as a shell script (ENOEXEC) */
    SH("no shebang 1\n", "data/noshbang a");
    EXPECT_OUT("a\n", 0, NULL, SH_PATH, "-c", "echo $1", "zero", "a");

    /* options */
    SHS("notreached\nX\n", 1, "set -e; (false; echo notreached) || :; echo X; (false); echo after-e $?");
    SHS("survived\n", 1, "set -e; false || true; if false; then :; fi; ! true; echo survived; false; echo not-here");
    SHS("", 1, "set -e; f() { false; echo no; }; f");
    SH("ok\n", "set -e; f() { false; return 0; }; f || echo bad; echo ok");
    SH("nounset-ok\n", "set -u; (echo $undefined_var) 2>/dev/null || echo nounset-ok");
    SH("ok\n", "set -u; echo ${undefined_var:-ok}");
    EXPECT_OUT("traced\n", 0, NULL, SH_PATH, "-xc", "echo traced 2>/dev/null");
    SH("+ echo hi\nhi\n", "exec 2>&1; set -x; echo hi");
    SH("", "set -n; echo not-run");
    SH("on\n", "set -o noglob; set -o | { while read n v; do [ $n = noglob ] && echo $v; done; :; }");

    /* background jobs */
    SH("waited 0\n", "sleep_b() { :; }; sleep_b & wait $!; echo waited $?");
    SH("3\n", "(exit 3) & wait $!; echo $?");
    SH("ok\n", "( exit 0 ) & p=$!; [ \"$p\" -gt 0 ] && wait $p && echo ok");
    SH("a\nb\n", "{ echo a > /tmp/sh_bg1; } & { echo b > /tmp/sh_bg2; } & wait; read x < /tmp/sh_bg1; read y < /tmp/sh_bg2; "
                "echo $x; echo $y");
    SH("127\n", "wait 999999; echo $?");
    SH("done\n", "i=0; while [ $i -lt 5 ]; do (exit 0) & i=$((i+1)); done; wait; echo done");
    /* a trapped signal interrupts wait with 128 + signal */
    SH("USR1\n", "trap ':' USR1; (while :; do :; done) & p=$!; "
                "( i=0; while [ $i -lt 3000 ]; do i=$((i+1)); done; kill -USR1 $$ ) & "
                "wait $p; r=$?; kill $p; kill -l $r");
    return prog_done("sh/exec");
}
