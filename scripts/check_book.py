#!/usr/bin/env python3
"""Checks that the book (book/) still says what the sources say.

usage: check_book.py                    checks
       check_book.py --write-syscalls   writes the table of the system calls again

It fails if:
- an excerpt (```c [src/mm/vmm.c]) isn't in its file anymore. The lines must be there
  one after the other; a line with only "..." skips some
- a path of the repository between backquotes doesn't exist
- the two languages don't have the same pages, with the same code and drawings
- a page isn't in .vitepress/chapters.mts, or the other way round
- the table of the system calls isn't that of <butos/syscall.h>

Broken links inside the book make its build fail instead.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BOOK = os.path.join(ROOT, "book")
# As isPath in book/.vitepress/config.mts
PATH = re.compile(r"(?:src|include|userland|scripts|ports|tests|rootfs|init|doc)/[\w.+/-]+|makefile|layout\.mk|toolchain\.mk")
SYSCALLS = "appendix/syscalls.md"
TABLE = re.compile(r"(?<=<!-- table -->\n).*?(?=<!-- end of the table -->)", re.S)

errors = []


def error(page, text):
    errors.append("%s: %s" % (page, text))


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def pages(top):
    found = set()
    for path, dirs, files in os.walk(top):
        dirs[:] = [d for d in dirs if d not in ("node_modules", ".vitepress", "public")]
        found |= {os.path.relpath(os.path.join(path, f), top) for f in files if f.endswith(".md")}
    return found


def blocks(text):
    """(info, lines) of each block of code"""
    return [(m[1].strip(), m[2].split("\n")[:-1]) for m in re.finditer(r"^```([^\n]*)\n(.*?)^```$", text, re.M | re.S)]


def find(part, lines, start):
    """Line after part in lines, from start on, or None. The indentation may be less, for all alike"""
    for at in range(start, len(lines) - len(part) + 1):
        indent = lines[at][:len(lines[at]) - len(lines[at].lstrip())]
        for less in range(len(indent) + 1):
            if all((p and indent[:less] + p) == s.rstrip() for p, s in zip(part, lines[at:at + len(part)])):
                return at + len(part)
    return None


def check_excerpt(page, source, code):
    path = os.path.join(ROOT, source)
    if not os.path.isfile(path):
        return error(page, "excerpt of %s, which doesn't exist" % source)
    lines, at, part = read(path).split("\n"), 0, []
    for line in code + ["..."]:
        if line.strip() != "...":
            part.append(line.rstrip())
            continue
        while part and not part[0]:
            part.pop(0)
        while part and not part[-1]:
            part.pop()
        if part:
            after = find(part, lines, at)
            if after is None:
                return error(page, "not in %s (anymore?):\n    %s" % (source, "\n    ".join(part)))
            at = after
        part = []


def check_page(page):
    text = read(os.path.join(BOOK, page))
    for info, code in blocks(text):
        m = re.search(r"\[([^]]+)\]", info)
        if m:
            check_excerpt(page, m[1], code)
    prose = re.sub(r"^```.*?^```$", "", text, flags=re.M | re.S)
    for m in re.finditer(r"`([^`\n]+)`", prose):
        if PATH.fullmatch(m[1]) and not os.path.exists(os.path.join(ROOT, m[1])):
            error(page, "%s doesn't exist" % m[1])
    for m in re.finditer(r'<Shot src="([^"]+)"', text):
        if not os.path.exists(os.path.join(BOOK, "public", "img", m[1])):
            error(page, "the image %s doesn't exist" % m[1])


def same_in_both(page):
    """What must be the same in the two languages: code (not the comments of commands), drawings, headings.
    Of the blocks of text, only the number of lines"""
    text = read(page)
    code = [(info, len(lines) if info == "text" else lines if "[" in info else
             [re.sub(r"\s+#.*", "", x) for x in lines]) for info, lines in blocks(text)]
    return code, re.findall(r'<(?:Diagram name|Shot src)="[^"]+"', text), len(re.findall(r"^##+ ", text, re.M))


def syscall_table():
    out = ["| | | |", "|--:|---|---|"]
    for m in re.finditer(r"^#define SYS_(\w+) +(\d+)(?: +/\* (.*?) \*/)?$",
                         read(os.path.join(ROOT, "include/uapi/butos/syscall.h")), re.M):
        if m[1] != "MAX":
            note = "`%s`" % m[3].replace("|", "\\|") if m[3] else ""
            out.append("| %s | `%s` | %s |" % (m[2], m[1], note))
    return "\n".join(out) + "\n"


def main():
    write = sys.argv[1:] == ["--write-syscalls"]
    if sys.argv[1:] and not write:
        sys.exit(__doc__)
    table = syscall_table()
    for page in (SYSCALLS, "it/" + SYSCALLS):
        path = os.path.join(BOOK, page)
        text = read(path)
        new = TABLE.sub(lambda m: table, text)
        if not TABLE.search(text):
            error(page, "no place for the table")
        elif write:
            with open(path, "w", encoding="utf-8") as f:
                f.write(new)
        elif new != text:
            error(page, "the table is old: scripts/check_book.py --write-syscalls")

    all_pages = pages(BOOK)
    english = {p for p in all_pages if not p.startswith("it" + os.sep)}
    italian = {p[3:] for p in all_pages if p.startswith("it" + os.sep)}
    for p in sorted(english ^ italian):
        error(p, "only in " + ("English" if p in english else "Italian"))
    listed = {"index.md"}
    for part in re.finditer(r"dir: '([\w-]+)'(.*?)^  \] \}", read(os.path.join(BOOK, ".vitepress", "chapters.mts")), re.M | re.S):
        listed |= {"%s/%s.md" % (part[1], f) for f in re.findall(r"file: '([\w-]+)'", part[2])}
    for p in sorted(listed ^ english):
        error(p, "not in chapters.mts" if p in english else "in chapters.mts, but there is no such page")

    for p in sorted(all_pages):
        check_page(p)
    for p in sorted(english & italian):
        for what, a, b in zip(("code", "drawings", "headings"), same_in_both(os.path.join(BOOK, p)),
                              same_in_both(os.path.join(BOOK, "it", p))):
            if a != b:
                error(p, "the two languages have different " + what)
    if errors:
        sys.exit("\n".join(errors) + "\n%d errors in the book" % len(errors))
    print("book: %d pages in two languages, %d excerpts agree with the sources" %
          (len(english), sum("[" in info for p in english for info, _ in blocks(read(os.path.join(BOOK, p))))))


if __name__ == "__main__":
    main()
