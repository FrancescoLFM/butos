/* awk: fields, patterns, ranges, arrays, functions, builtins, printf, getline, I/O */
#include "tt.h"

#define A BIN "awk"

static const char people[] = "alice 30 NY\nbob 25 LA\ncarol 35 NY\ndave 40 SF\neve 22 LA\n";

int main(void)
{
    /* fields and records */
    EXPECT_OUT("alice\nbob\ncarol\ndave\neve\n", 0, people, A, "{print $1}");
    EXPECT_OUT("NY 3\n", 0, "a b NY\n", A, "{print $NF, NF}");
    EXPECT_OUT("b\n", 0, "a:b:c\n", A, "-F:", "{print $2}");
    EXPECT_OUT("b c\n", 0, "a\tb c\td\n", A, "-F\\t", "{print $2}");
    EXPECT_OUT("b c\n", 0, "a\tb c\td\n", A, "-Ft", "{print $2}");
    EXPECT_OUT("3 \n", 0, ":x:\n", A, "BEGIN{FS=\":\"} {print NF, $1}");
    EXPECT_OUT("a-b-c\n", 0, "a b  c\n", A, "BEGIN{OFS=\"-\"} {$1=$1; print}");
    EXPECT_OUT("alice 60 NY\n", 0, "alice 30 NY\n", A, "{$2 = $2 * 2; print}");
    EXPECT_OUT("a b   e\n5\n", 0, "a b\n", A, "{$5 = \"e\"; print; print NF}");
    EXPECT_OUT("a b\n", 0, "a b c d\n", A, "{NF = 2; print}");
    EXPECT_OUT("3 s\n", 0, "x\n", A, "{$0 = \"q r s\"; print NF, $3}");
    EXPECT_OUT("2 a\n", 0, "  a  b  \n", A, "{print NF, $1}");
    EXPECT_OUT("3 c\n", 0, "a1b22c\n", A, "-F[0-9]+", "{print NF, $3}");

    /* patterns */
    EXPECT_OUT("alice 30 NY\ncarol 35 NY\ndave 40 SF\n", 0, people, A, "$2 > 28");
    EXPECT_OUT("2\n", 0, people, A, "/NY/ {n++} END {print n}");
    EXPECT_OUT("bob 25 LA\ncarol 35 NY\ndave 40 SF\n", 0, people, A, "NR==2,NR==4");
    EXPECT_OUT("2: bob 25 LA\n3: carol 35 NY\n4: dave 40 SF\n", 0, people, A, "/bob/,/dave/ {print NR\": \"$0}");
    EXPECT_OUT("alice 30 NY\nbob 25 LA\n", 0, people, A, "$1 ~ /^[ab]/");
    EXPECT_OUT("bob 25 LA\ncarol 35 NY\n", 0, people, A, "$1 !~ \"e$\"");
    EXPECT_OUT("a\nb\n", 0, "a\nb\na\nb\n", A, "!seen[$0]++");
    EXPECT_OUT("1\n3\n", 0, "1\n2\n3\n", A, "NR % 2");
    EXPECT_OUT("carol 35 NY\nend 3\n", 0, people, A, "/carol/ {print; exit} END {print \"end\", NR}");

    /* arithmetic, strings, comparisons */
    EXPECT_OUT("152 30.4\n", 0, people, A, "{s += $2} END {print s, s/NR}");
    EXPECT_OUT("1024 8 -4 1 -1 18\n", 0, NULL, A, "BEGIN {print 2^10, 2**3, -2^2, 7%3, -7%3, 2*3^2}");
    EXPECT_OUT("0.333333\n0.33\n0.333333\n", 0, NULL, A,
               "BEGIN {print 1/3; OFMT=\"%.2f\"; print 1/3; x = 1/3 \"\"; print x}");
    EXPECT_OUT("1000 0.3 100000000 123456789012\n", 0, NULL, A, "BEGIN {print 1e3, 0.1+0.2, 100000000, 123456789012}");
    EXPECT_OUT("1 1 1\n", 0, NULL, A, "BEGIN {x = \"10\"; y = 9; print (x < y), (\"10\" < \"9\"), (x+0 > y)}");
    EXPECT_OUT("num\n", 0, "3.0\n", A, "{ if ($1 == 3) print \"num\"; else print \"str\" }");
    EXPECT_OUT("str\n", 0, NULL, A, "BEGIN { x = \"3.0\"; if (x == 3) print \"num\"; else print \"str\" }");
    EXPECT_OUT("3 3\n4\n", 0, NULL, A,
               "BEGIN {x = y = 3; print x, y; x += 2; x -= 1; x *= 3; x /= 2; x %= 4; x ^= 2; print x}");
    EXPECT_OUT("3 4\n", 0, NULL, A, "BEGIN {a = 1; b = a++ + ++a; print a, b}");
    EXPECT_OUT("young\n", 0, "x 20\n", A, "{print ($2 < 30) ? \"young\" : \"old\"}");
    EXPECT_OUT("1 2 2x\n", 0, NULL, A, "BEGIN {print 1 \" \" 2, 1+2-1 \"x\"}");
    EXPECT_OUT("0 1 1\n", 0, NULL, A, "BEGIN {print length(x), x == 0, x == \"\"}");
    EXPECT_OUT("2 1\n", 0, NULL, A, "BEGIN {print 4/2, 8 / 2 / 4}");

    /* built-in functions */
    EXPECT_OUT("5 ell 3\n", 0, NULL, A, "BEGIN {print length(\"hello\"), substr(\"hello\",2,3), index(\"hello\",\"ll\")}");
    EXPECT_OUT("hello h llo |\n", 0, NULL, A,
               "BEGIN {print substr(\"hello\", 0), substr(\"hello\", -1, 3), substr(\"hello\", 2.7), substr(\"abc\", 5) \"|\"}");
    EXPECT_OUT("3 a c\n", 0, NULL, A, "BEGIN {n = split(\"a.b.c\", p, \".\"); print n, p[1], p[3]}");
    EXPECT_OUT("3 c\n", 0, NULL, A, "BEGIN {n = split(\"a1b22c\", p, /[0-9]+/); print n, p[3]}");
    EXPECT_OUT("0 0\n", 0, NULL, A, "BEGIN {n = split(\"\", p); print n, length(p)}");
    EXPECT_OUT("2 [foo] bar [foo]\n", 0, NULL, A, "BEGIN {s = \"foo bar foo\"; print gsub(/foo/, \"[&]\", s), s}");
    EXPECT_OUT("baa\n", 0, NULL, A, "BEGIN {s = \"aaa\"; sub(/a/, \"b\", s); print s}");
    EXPECT_OUT("1 baa\n", 0, NULL, A, "BEGIN {s = \"aaa\"; print gsub(/^a/, \"b\", s), s}");
    EXPECT_OUT("-a-b-c-\n", 0, NULL, A, "BEGIN {s = \"abc\"; gsub(/x*/, \"-\", s); print s}");
    EXPECT_OUT("hell& w&rld\n", 0, NULL, A, "BEGIN {s = \"hello world\"; gsub(/o/, \"\\\\&\", s); print s}");
    EXPECT_OUT("x<1>\n", 0, "x1\n", A, "{sub(/[0-9]/, \"<&>\"); print}");
    EXPECT_OUT("a!b\n", 0, NULL, A, "BEGIN {t = \"a.b\"; gsub(\"\\\\.\", \"!\", t); print t}");
    EXPECT_OUT("2 2 2\n", 0, NULL, A, "BEGIN {print match(\"foobar\", /o+/), RSTART, RLENGTH}");
    EXPECT_OUT("0 0 -1\n", 0, NULL, A, "BEGIN {print match(\"abc\", \"x\"), RSTART, RLENGTH}");
    EXPECT_OUT("ABCxyz\n", 0, NULL, A, "BEGIN {print toupper(\"abc\") tolower(\"XyZ\")}");
    EXPECT_OUT("-3 3\n", 0, NULL, A, "BEGIN {print int(-3.7), int(3.7)}");
    EXPECT_OUT("0.000 1.000 3.142\n1 0 4\n", 0, NULL, A,
               "BEGIN {printf \"%.3f %.3f %.3f\\n\", sin(0), cos(0), atan2(0, -1); print exp(0), log(1), sqrt(16)}");
    EXPECT_OUT("1 1\n", 0, NULL, A,
               "BEGIN {srand(1); a = rand(); srand(1); b = rand(); print (a == b), (a >= 0 && a < 1)}");

    /* printf */
    EXPECT_OUT("   42|ab   |3.14|ff|10|A|1.234568e+04\n", 0, NULL, A,
               "BEGIN {printf \"%5d|%-5s|%.2f|%x|%o|%c|%e\\n\", 42, \"ab\", 3.14159, 255, 8, 65, 12345.678}");
    EXPECT_OUT("     7|x   |2.2\n", 0, NULL, A, "BEGIN {printf \"%*d|%-*s|%.*f\\n\", 6, 7, 4, \"x\", 1, 2.25}");
    EXPECT_OUT("+5  5 00042 bee BEE 010\n", 0, NULL, A,
               "BEGIN {printf \"%+d % d %05d %x %X %#o\\n\", 5, 5, 42, 3054, 3054, 8}");
    EXPECT_OUT("005-z|   ab|h  45.7%\n", 0, NULL, A,
               "BEGIN {printf \"%s|%5.2s|%c %5.1f%%\\n\", sprintf(\"%03d-%s\", 5, \"z\"), \"abcdef\", \"hello\", 45.678}");
    EXPECT_OUT("3 0\n", 0, NULL, A, "BEGIN {printf(\"%d %d\\n\", \"3abc\", \"abc\")}");
    EXPECT_OUT("a\tb\\c\"d\n", 0, NULL, A, "BEGIN {printf \"a\\tb\\\\c\\\"d\\n\"}");

    /* arrays */
    EXPECT_OUT("LA 2\nNY 2\nSF 1\n", 0, people, A,
               "{a[$3]++} END {n = 0; for (k in a) n++; print \"LA\", a[\"LA\"]; print \"NY\", a[\"NY\"]; print \"SF\", a[\"SF\"]; if (n != 3) print \"bad\"}");
    EXPECT_OUT("yes\ngone\n", 0, NULL, A,
               "BEGIN {x[\"a\"]; if (\"a\" in x) print \"yes\"; delete x[\"a\"]; if (!(\"a\" in x)) print \"gone\"}");
    EXPECT_OUT("1 2\nin\n", 0, NULL, A,
               "BEGIN {a[1,2] = 3; for (k in a) { split(k, p, SUBSEP); print p[1], p[2] } if ((1,2) in a) print \"in\"}");
    EXPECT_OUT("2 0\n", 0, NULL, A, "BEGIN {x[1]; x[2]; for (k in x) n++; delete x; print n, length(x)}");
    EXPECT_OUT("0\n", 0, NULL, A, "BEGIN {a[\"x\"] = 1; a[\"y\"] = 2; for (k in a) delete a[k]; print length(a)}");
    EXPECT_OUT("no\nempty\nnow yes\n", 0, NULL, A,
               "BEGIN {if (!(3 in a)) print \"no\"; if (a[3] == \"\") print \"empty\"; if (3 in a) print \"now yes\"}");

    /* control flow */
    EXPECT_OUT("1\n3\n", 0, NULL, A, "BEGIN {while (i < 3) {i++; if (i == 2) continue; print i}}");
    EXPECT_OUT("0\n1\n2\n", 0, NULL, A, "BEGIN {do { print i + 0 } while (++i < 3)}");
    EXPECT_OUT("0\n1\n2\n", 0, NULL, A, "BEGIN {for (i = 0; i < 10; i++) { if (i == 3) break; print i }}");
    EXPECT_OUT("2\n3\n", 0, "1\n2\n3\n", A, "NR == 1 {next} {print}");
    EXPECT_OUT("b\n", 0, NULL, A, "BEGIN { if (0) print \"a\"\nelse print \"b\" }");
    EXPECT_OUT("2\n1\n0\n", 0, NULL, A, "\nBEGIN {\n   n = 3\n   while (n-- > 0)\n      print n\n}\n");
    EXPECT_OUT("", 3, "x\n", A, "BEGIN {exit 3} END {exit}");
    EXPECT_OUT("e\n", 0, NULL, A, "BEGIN {exit} END {print \"e\"}");
    EXPECT_OUT("3 y\n", 0, "x\ny\n", A, "END {print NR + 1, $0}");

    /* user functions */
    EXPECT_OUT("5\n3628800\n", 0, NULL, A,
               "function f(a, b) { return a + b }\nfunction fact(n) { return n <= 1 ? 1 : n * fact(n-1) }\n"
               "BEGIN {print f(2, 3); print fact(10)}");
    EXPECT_OUT("1 4 9 3\n", 0, NULL, A,
               "function fill(arr, i) { for (i = 1; i <= 3; i++) arr[i] = i*i } BEGIN {fill(q); print q[1], q[2], q[3], length(q)}");
    EXPECT_OUT("5050  \n", 0, NULL, A,
               "function g(n,   i, s) { for (i = 1; i <= n; i++) s += i; return s } BEGIN { print g(100), i, s }");
    EXPECT_OUT("22 25 30 35 40 \n", 0, people, A,
               "function qs(A, l, r,   i, last) { if (l >= r) return; last = l; for (i = l+1; i <= r; i++) "
               "if (A[i] < A[l]) swap(A, ++last, i); swap(A, l, last); qs(A, l, last-1); qs(A, last+1, r) }\n"
               "function swap(A, i, j,  t) { t = A[i]; A[i] = A[j]; A[j] = t }\n"
               "{ A[NR] = $2 } END { qs(A, 1, NR); for (i = 1; i <= NR; i++) printf \"%s \", A[i]; print \"\" }");

    /* variables from the command line, ARGV, ENVIRON */
    EXPECT_OUT("6 a\tb\n", 0, NULL, A, "-v", "x=5", "-v", "y=a\\tb", "BEGIN{print x+1, y}");
    EXPECT_OUT("2 awk\n", 0, NULL, A, "BEGIN {print ARGC, ARGV[0]}", "f");
    EXPECT_OUT("1\n", 0, NULL, A, "BEGIN {print (length(ENVIRON) > 0)}");

    /* files: multiple inputs, FILENAME/FNR, assignments, getline, redirection */
    prog_write_file("/tmp/aw1", "x 1\ny 2\n");
    prog_write_file("/tmp/aw2", "z 3\n");
    EXPECT_OUT("/tmp/aw1 1 1\n/tmp/aw1 2 2\n/tmp/aw2 1 3\n", 0, NULL, A, "{print FILENAME, FNR, NR}", "/tmp/aw1",
               "/tmp/aw2");
    EXPECT_OUT("/tmp/aw1\n/tmp/aw2\n", 0, NULL, A, "FNR==1{print FILENAME} {nextfile}", "/tmp/aw1", "/tmp/aw2");
    EXPECT_OUT("1 x\n1 y\n2 z\n", 0, NULL, A, "{print v, $1}", "v=1", "/tmp/aw1", "v=2", "/tmp/aw2");
    EXPECT_OUT("x 1\ny 2\n", 2, NULL, A, "{print}", "/tmp/nonexist", "/tmp/aw1");
    EXPECT_OUT("2\n", 0, NULL, A, "BEGIN {while ((getline line < \"/tmp/aw1\") > 0) n++; print n}");
    EXPECT_OUT("x 1\ny 2\nx 1\n", 0, NULL, A,
               "BEGIN { f = \"/tmp/aw1\"; getline l < f; print l; getline l < f; print l; close(f); getline l < f; print l }");
    EXPECT_OUT("-1\n", 0, NULL, A, "BEGIN {print (getline l < \"/tmp/nonexist\")}");
    EXPECT_OUT("b\nd\n", 0, "a\nb\nc\nd\n", A, "{getline; print}");
    EXPECT_OUT("x=b 2\n", 0, "a\nb\n", A, "NR==1 {getline x; print \"x=\" x, NR}");
    EXPECT_OUT("first: a\n", 0, "a\nb\n", A, "BEGIN {getline; print \"first:\", $0}");
    EXPECT_OUT("r:x\nr:1\nr:y\nr:2\n", 0, NULL, A,
               "{ print $1 > \"/tmp/aw3\"; print $2 >> \"/tmp/aw3\" } END { close(\"/tmp/aw3\"); "
               "while ((getline l < \"/tmp/aw3\") > 0) print \"r:\" l }",
               "/tmp/aw1");
    EXPECT_FILE("/tmp/aw3", "x\n1\ny\n2\n");
    prog_write_file("/tmp/aw4", "BEGIN { FS = \",\" }\n# comment\n{ total += $2 }\nEND {\n  print \"total\", total\n}\n");
    EXPECT_OUT("total 12\n", 0, "a,5\nb,7\n", A, "-f", "/tmp/aw4");
    EXPECT_OUT("", 0, NULL, A, "BEGIN {print \"e\" > \"/dev/stderr\"}");

    /* record separators */
    EXPECT_OUT("4: a|1|b\n2: c|3|\n", 0, "a:1\nb:2\n\n\nc:3\n", A, "BEGIN { RS = \"\"; FS = \":\" } { print NF \": \" $1 \"|\" $2 \"|\" $3 }");
    EXPECT_OUT("1 a\n2 b\n3 c\n\n", 0, "a;b;c\n", A, "BEGIN {RS=\";\"} {print NR, $0}");
    EXPECT_OUT("1=a\n2=b\n\n", 0, "a\n\n\nb\n", A, "BEGIN { RS = \"\\n\\n+\" } { print NR \"=\" $0 }");

    /* errors */
    EXPECT_OUT(NULL, 2, NULL, A, "BEGIN { print 1");
    EXPECT_OUT(NULL, 2, NULL, A, "BEGIN { x = 1 / 0 }");
    EXPECT_OUT(NULL, 2, NULL, A, "BEGIN { f() }");
    EXPECT_OUT(NULL, 2, NULL, A);

    /* pipes and system() need a shell */
    if (access("/bin/sh", X_OK) == 0) {
        EXPECT_OUT("got hi\ngot there\n", 0, NULL, A,
                   "BEGIN {while ((\"echo hi; echo there\" | getline line) > 0) print \"got\", line}");
        EXPECT_OUT("x\ny\n", 0, NULL, A, "BEGIN {print \"x\" | \"cat\"; close(\"cat\"); print \"y\"}");
        EXPECT_OUT("3\n", 0, NULL, A, "BEGIN {print system(\"exit 3\")}");
    }
    unlink("/tmp/aw1");
    unlink("/tmp/aw2");
    unlink("/tmp/aw3");
    unlink("/tmp/aw4");
    return prog_done("awk");
}
