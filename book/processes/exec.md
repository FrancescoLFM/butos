# Running a program

`fork` makes a copy of the process; `execve` replaces what it runs. The process stays the same: same number, same parent, same open files. Everything in its memory is thrown away and made again from a file.

## What is in the file

Programs are in the ELF format. For the kernel only one part of it counts, the *program headers*: a short list that says "take these bytes of the file, put them at this address, with these permissions". Typically there are two or three: the code, readable and executable; the constants; the variables, writable.

One of the headers may be of another type, `PT_INTERP`: it is the path of another program that has to be loaded together with this one. It is the dynamic linker, which has [its own chapter](../programs/dynamic-linker).

## Loading without reading

The kernel doesn't read the program. It creates the regions, connected to the file, and lets [page faults](../memory/address-spaces) do the rest:

```c [src/proc/exec.c]
        if (!err)
            err = mm_map_image(mm, start, file_end, elf_prot(ph->p_flags), vp, ph->p_offset / PAGE_SIZE);
        if (!err && ph->p_memsz > ph->p_filesz)
            err = zero_tail(mm, data_end, MIN(file_end, vaddr + ph->p_memsz));
```

The second statement is for the variables without an initial value. They aren't in the file (that would be a waste of zeros), so the memory size of a segment is larger than its file size, and the difference must read as zero. Whole pages are easy, they are ordinary empty memory. The last page of the file is shared between the two, and its tail must be cleaned by hand.

A program of several megabytes, like the web browser, starts by loading a few pages. The ones never executed are never read.

## The first stack

How does a program receive its arguments? The kernel writes them on its stack, before it starts:

```text
0xC0000000  strings: "ls" "-l" "HOME=/root" ...
            auxiliary vector: page size, entry point, user...
            NULL
            envp[0], envp[1] ...
            NULL
            argv[0], argv[1] ...
    ESP ->  argc
```

This layout is the same on every Unix for i386. The first instructions of the C library take `argc` from there, compute where `argv` and `envp` are, and call `main`. The *auxiliary vector* is for the library and the linker: what they need to know and couldn't find out by themselves.

## Scripts

If the file begins with `#!`, the rest of the line is the interpreter. The kernel puts it in front of the arguments and starts over with that program:

```c [src/proc/exec.c]
        err = shebang_argv(line, path, argv);
        if (err)
            return err;
        /* The interpreter is the first word of the new argv */
        return exec_image(p, argv->buf, argv, envp, depth + 1);
```

So `./script a b` becomes `/bin/sh ./script a b`. An interpreter may be a script too, up to a depth: two scripts that name each other would never end.

## The point of no return

If the file doesn't exist, or is damaged, `execve` returns an error and the program goes on. So everything that may fail is done on a *new* address space, while the old one is still in place. Only when nothing can go wrong anymore the two are swapped. At that point:

- the other threads of the process end;
- files opened with `O_CLOEXEC` are closed;
- signal handlers go back to the default, because the functions they pointed to are gone;
- if the program is *set-user-ID*, like `su`, the process takes the identity of its owner.

## Choices and limits

Programs are at fixed addresses, and even the position independent ones are always loaded at the same place. Real systems choose a random address each time, to make attacks harder (ASLR). Here, debugging was worth more.

## Try it

```sh
od -A d -t x1 -N 64 /bin/ls
printf '#!/bin/echo I was called as:\n' > /tmp/args; chmod +x /tmp/args; /tmp/args a b
```

The file begins with `7f 45 4c 46`, that is `7f` and "ELF". The second line shows what the kernel does with a script. `/tmp/args` became an argument of `echo`.

## Sources

`src/proc/exec.c`, `doc/dynlink.md`
