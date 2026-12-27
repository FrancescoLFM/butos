# The shell

`/bin/sh` is a program like the others. It has no special powers: what it does, any program could do. But it has two natures. It's the place where you type commands, and it's a programming language, with variables, loops and functions. `userland/sh/` has both, in less than 10,000 lines.

## The loop

Reduced to the bone, a shell is this:

1. read a line;
2. `fork`;
3. in the child, `execve` the command;
4. in the parent, `wait`.

Between `fork` and `exec` there is an interval in which the child is still the shell, but is already another process. That is where redirections happen. For `ls > list`, the child opens `list`, puts it in place of descriptor 1, and then becomes `ls`. `ls` writes on descriptor 1, as always, and knows nothing about it. That's why Unix has two calls where others have one.

## Pipelines

`ls | sort | head` is three children and two [pipes](../files/synthetic). Each child has one or both of its standard descriptors replaced:

```c [userland/sh/exec.c]
            if (i < n->pipe.n - 1) {
                close(pfd[0]);
                if (pfd[1] != 1) {
                    dup2(pfd[1], 1);
                    close(pfd[1]);
                }
            }
```

The `close` calls matter as much as the rest. A writing end left open somewhere and `sort` would wait for ever for an end of file that can't come.

## From text to commands

The parser is a classic of the kind described in textbooks: it reads words and operators and builds a tree. `a && b | c` becomes an "and" node with `a` on one side and the pipeline on the other.

The real complexity is in the words. `"$HOME"/*.c` has to go through, in this order:

1. replacement of variables, of `$(commands)` and of `$((arithmetic))`;
2. division into several words, where the *result* of a replacement contains spaces;
3. `*` and `?`, compared with the names of the files;
4. removal of the quotes.

Quotes change the behavior of each step, and they can cover part of a word. So the shell remembers for every *single character* whether it was between quotes. That is the reason why `"$file"` and `$file` are different things when the name has a space in it: with the quotes, step 2 is skipped.

## What can't be a program

Why is `cd` built into the shell? Because the working directory belongs to the process. A `/bin/cd` would change its own, and exit. The same goes for `exit`, `export`, `read`, `wait`. Others, like `echo` and `test`, are built in only to be faster: `/bin/echo` is there too.

## Typing

When it's interactive, the shell puts the [terminal](../devices/terminals) in raw mode and does the editing by itself: arrows, history, completion with Tab. Then it has to manage the jobs: each pipeline in its own group, the terminal assigned to the one in the foreground, and taken back at the end. If this last step is forgotten, the shell stops itself at the next `read`, for being in the background.

## Try it

```sh
x='a  b'; echo $x; echo "$x"
for i in 1 2 3; do echo $i; done | (read a; read b; echo $b)
echo hello | read v; echo "v is: $v"
f() { [ $1 -le 1 ] && echo 1 || echo $(($1 * $(f $(($1 - 1))))); }; f 10
```

In the third line `v` is empty: each part of a pipeline is a child, and its variables die with it. The last line computes a factorial, creating a process for each level.

## Sources

`userland/sh/parse.c`, `userland/sh/expand.c`, `userland/sh/exec.c`, `userland/sh/jobs.c`, `doc/shell.md`
