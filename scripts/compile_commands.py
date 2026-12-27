#!/usr/bin/env python3
"""Generate compile_commands.json for editors (VS Code C/C++, clangd).

Runs `make -Bn` in every C build directory and records each compile
command with its working directory: the kernel, userland and the tests use
different include roots and flags, so a single global set of flags cannot
describe them correctly.
"""
import glob
import json
import os
import re
import shlex
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIRS = ["src", "src/boot"] + sorted(
    os.path.dirname(m) for pattern in ("userland/*/makefile", "userland/*/*/makefile", "tests/*/makefile")
    for m in glob.glob(pattern, root_dir=ROOT))
SOURCE_EXT = (".c", ".s", ".S")


def commands(rel_dir):
    directory = os.path.join(ROOT, rel_dir)
    if not os.path.isfile(os.path.join(directory, "makefile")):
        return []
    env = dict(os.environ, LC_ALL="C")
    out = subprocess.run(["make", "-wBn", "-C", directory], env=env,
                         capture_output=True, text=True).stdout
    entries = []
    dirs = [directory]      # makefiles run others (the libc, ...)
    for line in out.splitlines():
        moved = re.match(r"make\S*: (Entering|Leaving) directory [`'](.*)'$", line)
        if moved:
            if moved.group(1) == "Entering":
                dirs.append(moved.group(2))
            elif len(dirs) > 1:
                dirs.pop()
            continue
        try:
            args = shlex.split(line)
        except ValueError:
            continue
        if not args or not args[0].endswith("gcc") or "-c" not in args:
            continue
        for arg in args[1:]:
            if arg.endswith(SOURCE_EXT):
                entries.append({
                    "directory": dirs[-1],
                    "file": os.path.normpath(os.path.join(dirs[-1], arg)),
                    "arguments": args,
                })
    return entries


def main():
    db = {}
    for d in DIRS:
        for e in commands(d):
            if os.path.exists(e["file"]):
                db.setdefault((e["file"], tuple(e["arguments"])), e)
    db = list(db.values())
    path = os.path.join(ROOT, "compile_commands.json")
    with open(path, "w") as f:
        json.dump(db, f, indent=2)
    print(f"{path}: {len(db)} entries", file=sys.stderr)


if __name__ == "__main__":
    main()
