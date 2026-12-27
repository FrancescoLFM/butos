# The dynamic linker

The file manager uses GTK, which uses Pango, which uses GLib, which uses the C library: 40 libraries or so. If each program had its own copy inside, the desktop would take much more room, and correcting a bug in one library would mean compiling everything again. With *shared libraries* there is one copy, on the disk and in memory. The price is that every program, at each start, has to be put together.

<Diagram name="dynlink" />

## The interpreter

A dynamic program has the name of its linker written inside, and the kernel [loads both](../processes/exec), then starts the *linker*. In butos the linker and the C library are the same file, `/lib/libc.so.1`. The library is always needed, and there is one less thing to find.

It starts in an odd condition. It is itself a library, loaded at an address that nobody knew in advance, and the addresses inside it haven't been corrected yet. The one that should correct them is it. The first function must therefore work without using any global variable, and without calling others in the usual way, until it has fixed itself.

## Loading

Then it reads from the program the list of the libraries it needs, and maps each one with `mmap`; each of these has its own list. The order is by levels: first those of the program, then those of the libraries. The code pages are the same [frames](../memory/cow-and-mmap) for all the processes, and only what is written gets copied.

## Relocations

A library can't know where it will be, nor where `printf` is. When it was compiled, wherever an absolute address was needed, the static linker left a note: "at this point, write the address of this symbol". The dynamic linker goes through the notes:

```c [userland/libc/src/ldso/dynlink.c]
        case R_386_32:
            *at += value;
            break;
...
        case R_386_GLOB_DAT:
        case R_386_JMP_SLOT:
            *at = value;
            break;
```

`at` is where to write, `value` is the address found by looking for the name in all the libraries, in order. The first one that has it wins. For this reason a program can define its own `malloc`, and the libraries will use it.

To avoid modifying the code, which must stay shared, the addresses are all together in a table of data, the GOT, and the code goes through there. So the changed pages are few.

### Finding a name

GTK alone has thousands of symbols. Each library has a hash table made by the compiler, with a filter in front (*Bloom filter*) that answers "certainly not here" with a single memory access. With 40 libraries, this is the answer 39 times out of 40.

Many systems postpone the search for a function until the first call (*lazy binding*). Butos does everything at once: starting is a little slower, but a missing symbol is discovered immediately and not after an hour.

## While running

`dlopen` loads a library when the program asks for it. The plugins of the panel, the image formats, the themes work like this. `dlclose` does nothing: really unloading a library, when something could still have pointers inside it, is a source of trouble that isn't worth the memory it saves.

## Security

`LD_PRELOAD` makes a program load a library of your choice *before* the others. Useful for debugging. But what if the program is `su`, which runs as root? The kernel tells the linker that the program has privileges the user doesn't have, and the linker ignores those variables. Forgetting this has given root to anyone, on more than one system.

## Try it

```sh
ldd /bin/ls
ldd /usr/bin/xterm              # with the desktop installed
ls -l /lib/ld-butos.so.1
```

`ldd` is the linker itself, called by another name: instead of starting the program, it prints what it would have loaded.

## Sources

`userland/libc/src/ldso/dynlink.c`, `src/proc/exec.c`, `doc/dynlink.md`
