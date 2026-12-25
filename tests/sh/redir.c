/* Redirections and here-documents (only builtins and cat-free constructs) */
#include "sht.h"

int main(void)
{
    SH("a\nb\n", "echo a > /tmp/shr1; echo b >> /tmp/shr1; while read l; do echo $l; done < /tmp/shr1");
    SH("b\n", "echo a > /tmp/shr1; echo b > /tmp/shr1; read l < /tmp/shr1; echo $l");
    SH("out\nerr\n", "{ echo out; echo err >&2; } 2>&1");
    SH("", "echo hidden >/dev/null");
    SH("", "{ echo e >&2; } 2>/dev/null");
    SH("via3\n", "exec 3>/tmp/shr2; echo via3 >&3; exec 3>&-; read l </tmp/shr2; echo $l");
    SH("1\n", "exec 3>&-; echo x >&3; echo $?");
    SH("rw\n", "echo rw > /tmp/shr3; exec 4<>/tmp/shr3; read l <&4; echo $l; exec 4<&-");
    SH("noclobber\ny\n",
       "echo hello > /tmp/shr4; set -C; echo x > /tmp/shr4 2>/dev/null || echo noclobber; echo y >| /tmp/shr4; "
       "read l </tmp/shr4; echo $l");
    SH("2\n", "{ echo a; echo b; } > /tmp/shr5; n=0; while read l; do n=$((n+1)); done < /tmp/shr5; echo $n");
    SH("x\n", "echo x 2>&1 >/dev/null 1>&2 2>/dev/null | { :; }; echo x");
    SH("in-group\n", "{ read l; echo $l; } <<EOF\nin-group\nEOF");

    /* here-documents */
    SH("line1 /root\n  tab\n", "HOME=/root; while IFS= read -r l; do echo \"$l\"; done <<EOF\nline1 $HOME\n  tab\nEOF");
    SH("no $expand\n", "while IFS= read -r l; do echo \"$l\"; done <<'E2'\nno $expand\nE2");
    SH("tab stripped\n", "read -r l <<-EOF\n\t\ttab stripped\n\tEOF\necho \"$l\"");
    SH("a 2 b $x \\\n", "IFS= read -r l <<EOF\na $((1+1)) `echo b` \\$x \\\\\nEOF\necho \"$l\"");
    SH("from a\nfrom b\n", "read a <<A; read b <<B\nfrom a\nA\nfrom b\nB\necho \"$a\"; echo \"$b\"");
    SH("in function arg\n", "f() {\n  read -r l <<EOF\nin function $1\nEOF\n  echo \"$l\"\n}\nf arg");
    SH("x,y\n", "IFS=, read a b <<EOF\nx,y\nEOF\necho $a,$b");
    SH("cmdsub in heredoc\n", "read -r l <<EOF\n$(echo cmdsub in heredoc)\nEOF\necho \"$l\"");
    /* a large here-doc (written by a helper process) */
    SH("3000\n",
       "body=$(i=0; while [ $i -lt 3000 ]; do echo line$i; i=$((i+1)); done); "
       "n=0; while read l; do n=$((n+1)); done <<EOF\n$body\nEOF\necho $n");
    SH("err\n", "f() { echo err >&2; }; f 2>&1");
    SH("1\n", "echo x > /nonexistent_dir/f 2>/dev/null; echo $?");
    SH("1\n", "read x < /nonexistent_file 2>/dev/null; echo $?");
    return prog_done("sh/redir");
}
