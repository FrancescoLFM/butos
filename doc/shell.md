# The shell: `/bin/sh`

`userland/sh/` builds a POSIX shell installed as `/bin/sh` and `/bin/butosh`.
init runs it as the login shell (`-sh`) on the console; `/etc/rc` and every
`#!/bin/sh` script run through it too.

## Invocation

    sh [-aCefimnuvx] [-o option]... [-l] [script [arg...]]
    sh [options] -c command_string [name [arg...]]
    sh [options] -s [arg...]

- `-c` runs the string; `$0` is `name` (or `sh`), then the arguments.
- With a script name, runs that file (searched in `$PATH` if it has no `/`);
  a missing script exits 127, an unreadable one 126.
- `-s` (or no operands) reads commands from standard input.
- `-i` forces interactive mode; it is the default when stdin and stderr are
  terminals.
- `-l`, `--login` or an `argv[0]` starting with `-`: login shell, reads
  `/etc/profile` then `$HOME/.profile`. Interactive shells then read the file
  named by `$ENV`.
- `--version` prints the version.

Defaults: `PATH=/bin:/usr/bin:/sbin:/usr/sbin` if unset, `IFS` space/tab/newline,
`PS1` `$ ` (`# ` for root), `PS2` `> `, `PS4` `+ `, `PPID`, `PWD`, `OPTIND=1`.

## Language

Everything in POSIX.1-2017 "Shell Command Language":

- quoting: `\`, `'...'`, `"..."`, plus `$'...'` (C escapes);
- parameters: `$name`, `${name}`, positional `$1`...`${10}`, special
  `$@ $* $# $? $- $$ $! $0`; `"$@"` keeps the arguments separate;
- `${p:-w} ${p-w} ${p:=w} ${p=w} ${p:?w} ${p?w} ${p:+w} ${p+w} ${#p}`,
  `${p%w} ${p%%w} ${p#w} ${p##w}` (patterns as in `case`);
- command substitution `$(...)` (nested, with any construct inside) and
  `` `...` ``; arithmetic `$((...))` with the full C operator set on
  `intmax_t` (assignments, `++`/`--`, `?:`, `,`, `0x`, octal, `base#n`);
- tilde expansion (`~`, `~/x`, `~user` via `getpwnam`, also after `:` in
  assignments), field splitting on `$IFS`, pathname expansion (`* ? [...]`,
  `[!...]`; off with `set -f`), quote removal;
- redirections `< > >| >> <> <& >&`, `n>&-`, any fd number, here-documents
  `<<` and `<<-` (quoted delimiter = no expansion);
- pipelines (all commands run at the same time, each in its own process),
  `!`, `&&`, `||`, `;`, `&`, `( ... )`, `{ ...; }`;
- `if/elif/else`, `while`, `until`, `for` (also without `in`), `case`
  (with `(pattern)`, `|`, `;;` and `;&` fall-through);
- functions `name() compound-command` (and `function name`), `local`,
  `return`, recursion; `break N`, `continue N`;
- aliases (expanded when a command is read), `#` comments, line continuation.

Exit statuses: 127 command not found, 126 found but not executable, 128+N
killed by signal N, 2 syntax errors and misuse of special builtins.
A file that is executable but not an ELF and has no `#!` (ENOEXEC) is run
as a shell script.

## Builtins

Special: `: . break continue eval exec exit export readonly return set shift
times trap unset`.

Regular: `alias unalias bg fg jobs cd command echo false getopts hash help
history kill local printf pwd read test [ true type ulimit umask wait`.

Notes:

- `set -a -C -e -f -m -n -u -v -x`, `-o name` / `+o name` (`allexport
  noclobber errexit noglob monitor noexec nounset verbose xtrace notify
  ignoreeof pipefail`), `set -o` lists them, `set --` sets the arguments;
- `cd [-L|-P] [dir|-]` uses `$CDPATH`, keeps `$PWD`/`$OLDPWD` logical;
- `read [-r] [-s] [-p prompt] [-d delim] [-n count] [name...]` splits on
  `$IFS`, default variable `REPLY`;
- `echo` takes `-n`, `-e`, `-E` (no escapes by default); `printf` has the
  full format set (`%d %i %o %u %x %X %e %f %g %a %c %s %b`, flags, `*`),
  reusing the format for the remaining arguments;
- `kill [-s SIG | -SIG] pid|%job...`, `kill -l [status]`;
- `trap [action] SIG...` (`EXIT`/`0`, names with or without `SIG`, numbers),
  `trap` alone lists them; traps run between commands and interrupt `wait`;
- `type`, `command -v/-V/-p`; `hash` is accepted (no cache is kept);
- `umask [-S] [mode]` (octal or symbolic); `ulimit` only reports
  `unlimited`.

## Job control

Interactive shells put every job in its own process group and give it the
terminal (`tcsetpgrp`). Ctrl+Z stops the foreground job (`[1]+ Stopped`),
`fg`/`bg` resume it, `jobs` lists the jobs (`-l` with pids, `-p` pids only),
`%n %+ %- %% %string %?string` name them, finished background jobs are
reported (`Done`) before the next prompt, or at once with `set -b`.
`wait` waits for all or the given jobs. The interactive shell ignores
SIGINT (Ctrl+C just cancels the line), SIGQUIT, SIGTERM and, with job
control, SIGTSTP/SIGTTIN/SIGTTOU; commands start with the default
dispositions. `exit` with stopped jobs warns once.

Without job control (scripts), background commands get `/dev/null` as stdin.

## Prompt

`PS1` and `PS2` undergo parameter expansion, command substitution and
arithmetic expansion after these escapes:

| escape | meaning |
| --- | --- |
| `\u` | user name (`$USER`, else from the uid) |
| `\h` / `\H` | host name up to the first `.` / full |
| `\w` / `\W` | current directory with `$HOME` shown as `~` / its last component |
| `\$` | `#` for root, else `$` |
| `\s` / `\v` | shell name / version |
| `\j` | number of jobs |
| `\!` / `\#` | history number / command number |
| `\t \T \@ \A` | time (24h with seconds, 12h, am/pm, 24h HH:MM) |
| `\d` | date (`Wed Dec 25`) |
| `\n \r \a \e \\` | newline, carriage return, bell, escape, backslash |
| `\NNN` | octal character |
| `\[ \]` | start/end of non-printing characters (colour codes) |

`/etc/profile` sets `PS1='\u@\h:\w\$ '`.

## Line editing

Used when stdin is a terminal (termios raw mode); other input is read plainly.

| key | action |
| --- | --- |
| Left / Right, Ctrl+B / Ctrl+F | move one character |
| Home / End, Ctrl+A / Ctrl+E | start / end of line |
| Backspace, Ctrl+H | delete before the cursor |
| Delete | delete under the cursor |
| Ctrl+D | delete under the cursor; on an empty line, end of input (`exit`, unless `ignoreeof`) |
| Ctrl+K / Ctrl+U | cut to end / to start of line |
| Ctrl+W | cut the previous word |
| Ctrl+Y | paste the last cut |
| Ctrl+T | swap two characters |
| Ctrl+L | clear the screen |
| Ctrl+C | cancel the line (status 130) |
| Up / Down, Ctrl+P / Ctrl+N | history |
| Tab | complete a command name (builtins, functions, aliases, `$PATH`) or a file name; a second Tab lists the matches |
| Enter, Ctrl+J | run the line |

The line scrolls horizontally when it is wider than the terminal. History
keeps `$HISTSIZE` (default 500) entries and is saved to `$HISTFILE`
(default `$HOME/.sh_history`) on exit; `history` lists it.

## Startup files

- `/etc/profile`: PATH, HOME, USER, TERM, EDITOR, the prompt, aliases
  `ll` / `la`, umask.
- `$HOME/.profile` (`/root/.profile`): personal settings.
- `$ENV`: read by interactive shells after the profiles.

## Limitations

- No `fc`, history expansion (`!!`) or vi editing mode.
- No arrays, `[[ ]]`, `select`, process substitution or other bash
  extensions (beyond `$'...'`, `local`, `function name`, `;&`, `pipefail`
  and `echo -e`).
- `ulimit` cannot set limits (the kernel has none) and `hash` keeps no table.
- Line editing assumes one byte per character (no UTF-8 cursor handling).
- Only `intmax_t` arithmetic, no floating point in `$((...))`.

## The editor: `texted`

`/usr/bin/texted [file]` (also `/usr/bin/edit`, `$EDITOR`): full-screen,
status bar with file name, modified flag, line count and cursor position.

| key | action |
| --- | --- |
| arrows, Home/End, PgUp/PgDn, Ctrl+A/Ctrl+E | move |
| Enter, Backspace, Delete, Tab | edit (Tab inserts spaces up to the next multiple of 4) |
| Ctrl+S / Ctrl+W | save / save as |
| Ctrl+O | open another file |
| Ctrl+Q | quit (asks if there are unsaved changes) |
| Ctrl+F | incremental search (arrows: previous/next match, Esc: back) |
| Ctrl+N, F3 | next match |
| Ctrl+G | go to line |
| Ctrl+K / Ctrl+U | cut the line (repeat to cut several) / paste them |
| Ctrl+L | toggle line numbers |
| Ctrl+T | open a terminal in the lower half; then, switch between it and the text |
| Ctrl+Y | language of the colors: none, C, shell, assembly, NASM, that of the file |
| Ctrl+R | redraw |

Tabs in a file are kept and shown as 8 columns; long lines scroll
horizontally. `texted --self-test` checks the buffer code and the colors.

C, shell and assembly are colored. The language comes from the name of the file (`.c .h`,
`.sh .bash .ksh`, `/etc/rc`, `/etc/profile`, `.profile` and the like, `.s .S` for GNU as, `.asm .nasm`
for the syntax of NASM), otherwise from a `#!` line that names a shell. The status bar says which one
it is.

`userland/texted/syntax.c` does it, for the editor below too. It isn't a parser: it goes through a line
at a time, from the state in which the one before ended (inside a comment, a string, a here-document,
a `$(...)` in a string...). An editor keeps the state at the end of every line, and after a change
starts again from that line, up to the last one on the screen. A language is a function that gives a
class to every byte and returns the state; it goes in the `switch` of `hl_line`, with its names in
`hl_detect` and a few lines in `hl_self_test`.

The colors are named among the 16 of the terminal: in the terminals of the desktop they are those of
`gtexted` (`doc/xfce.md`), on the console those of a PC.

### The terminal inside

Ctrl+T runs `$SHELL` in the lower half of the screen, in the directory of the file. While the terminal has the keyboard,
every key goes to it except Ctrl+T, which goes back to the text; the last line says so. `exit` closes
it, and so does leaving the editor (the shell gets SIGHUP).

`userland/texted/term.c` is a small terminal emulator: the shell runs on a pseudo terminal, what it writes changes a
grid of cells, and the editor draws the cells. It knows what full-screen programs of butos use (colors, scroll
region, alternate screen, line drawing), so `texted` runs inside itself. There is no scrollback.

### In a window: `gtexted`

`/usr/bin/gtexted [file]`, or "Texted" in the menu of Xfce: the same colors in a GTK 2 window
(`userland/texted/gtk`), with undo, the clipboard, menus and the mouse. It is built by `ports/port`
(`make xfce`, or `ports/port build gtexted`), since it takes GTK.

The keys are those of desktop programs: Ctrl+N new, O open, S save, Shift+S save as, Q quit, Z undo,
Shift+Z redo, X C V clipboard, F find (Enter next, Shift+Enter previous, Esc closes), F3 and Shift+F3
next and previous match, G go to line, L line numbers. Ctrl+K cuts a line as in the terminal, but into the
clipboard, and Tab inserts spaces there too. The language is in "View", "Colors".

Ctrl+T, or "View", "Terminal", opens a terminal below the text, here with the widget of the terminal of Xfce (VTE):
scrollback, and the mouse to select. Ctrl+Shift+C and Ctrl+Shift+V copy and paste in it. The other keys work as in
the console version: all to the shell but Ctrl+T.

Files that aren't UTF-8 are taken for Latin-1 and saved as such, or in UTF-8 if they got other
characters. Both editors end lines with `\n` and don't keep `\r\n`.
