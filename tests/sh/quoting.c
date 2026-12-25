/* Quoting, quote removal, comments, line continuation */
#include "sht.h"

int main(void)
{
    SH("single $x\n", "echo 'single $x'");
    SH("a b\n", "echo a\\ b");
    SH("$x\n", "echo \\$x");
    SH("v=1 [v=1]\n", "x=1; echo v=$x \"[v=$x]\"");
    SH("it's\n", "echo 'it'\"'\"'s'");
    SH("nested \"quotes\"\n", "echo \"nested \\\"quotes\\\"\"");
    SH("a$b a\\$b a\\b \\a\n", "printf '%s ' \"a\\$b\" 'a\\$b' \"a\\\\b\"; printf '%s\\n' \"\\a\"");
    SH("[a  b]\n", "x='a  b'; echo \"[$x]\"");
    SH("[]\n", "printf '[%s]\\n' ''");
    SH("[][]\n", "printf '[%s]' \"\" ''; echo");
    SH("tab\tin\n", "echo \"tab\tin\"");
    SH("a\nb\n", "echo a # a comment\necho b #another");
    SH("x#y\n", "echo x#y");
    SH("joined\n", "echo jo\\\nined");
    SH("ab\n", "echo \"a\\\nb\"");
    SH("$HOME\n", "x='$HOME'; echo \"$x\"");
    SH("*\n", "a='*'; echo \"$a\"");
    SH("a\tb\n", "echo $'a\\tb' 2>/dev/null || printf 'a\\tb\\n'");
    SH("quoted default\n", "echo \"${unset_v:-\"quoted default\"}\"");
    SH("}\n", "echo ${unset_v:-'}'}");
    SH("x\n", "echo \"\"x\"\"");
    SH("if then fi\n", "echo if then fi");
    SH("{ }\n", "echo { }");
    return prog_done("sh/quoting");
}
