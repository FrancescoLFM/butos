# Shared libraries and the dynamic linker

Programs use the shared libc, `/lib/libc.so.1`, unless their makefile says `STATIC = 1`:
`/sbin/init` and `/bin/sh` do, so that a system with a broken `/lib` still starts. What
`tcc` makes is static too.

`/lib/libc.so.1` is one file for everything: libc, math, threads, `dlopen` and the dynamic
linker itself (`userland/libc/src/ldso/dynlink.c`). `/lib/ld-butos.so.1`, the interpreter
written in programs, and `/usr/bin/ldd` are links to it.

## How a program starts

1. `execve` (`src/proc/exec.c`) maps the segments of the program and those of its interpreter
   (`PT_INTERP`). The pages are those of the file, read when needed and shared by all the
   processes that run it; the ones that are written are copied. While a program runs its file
   can't be written (`ETXTBSY`); it can be deleted or replaced.
2. The linker relocates itself, loads the libraries (`DT_NEEDED`), breadth first, and binds
   every symbol: there is no lazy binding, a missing symbol is an error at the start.
3. `__libc_start` runs the constructors, those of the needed libraries first, then `main`.

Position independent programs (`-pie`) are loaded at 0x08000000: always the same address.

## Where libraries are looked for

A name with a slash is a path. Otherwise, in this order:

1. `LD_LIBRARY_PATH`
2. `DT_RPATH`, then `DT_RUNPATH` of who needs it (`$ORIGIN` is its directory)
3. `/lib`, `/usr/lib`, `/usr/local/lib`

`LD_PRELOAD` loads other libraries first. Set-user-ID programs ignore both variables, which
are removed from their environment, and `$ORIGIN`.

    ldd /usr/bin/xterm
    /lib/ld-butos.so.1 --library-path DIR PROGRAM [ARGUMENT...]

## Making them

In a makefile that includes `userland/mk/libc.mk`:

    lib.o: CFLAGS := $(filter-out -fno-pie,$(CFLAGS)) $(BUTOS_PIC)
    libfoo.so.1: lib.o $(LIBC_B)/libc.so.1
            $(call BUTOS_LINK_SO,lib.o,$@,libfoo.so.1)
    prog: prog.o libfoo.so.1
            $(call BUTOS_LINK_DYN,prog.o libfoo.so.1,$@)

(`tests/dl/makefile` is an example.) `ports/port` builds the libraries of the ports shared.
A change to a library, or to the libc, doesn't need the programs to be built again, as long
as its interface is the same.

## `<dlfcn.h>`

`dlopen dlsym dlclose dlerror dladdr`, and `dl_iterate_phdr` of `<link.h>`, with
`RTLD_GLOBAL/LOCAL/NOLOAD/DEFAULT/NEXT`. In static programs they are there but always fail.

* `RTLD_LAZY` is the same as `RTLD_NOW`.
* `dlclose` does nothing: destructors run when the program ends.
* The variables of each thread (`__thread`) of a library loaded by `dlopen` are allocated when a
  thread first uses them. A library compiled with `-ftls-model=initial-exec` can only be there
  from the start.
* Functions of the libc call each other directly (`-Bsymbolic-functions`): a program that
  defines `malloc` has its own for itself and for the other libraries, not for the libc.
* No symbol versions, no `/etc/ld.so.conf` or cache, no `DT_RELR` or `IFUNC`.

## Tests

`tests/dl/`: order of constructors and destructors, variables and function pointers seen from
the program and the libraries, threads, `dlopen`, search paths, set-user-ID programs, sharing of
memory, damaged files. The suite `libcso` is `tests/libc` linked with the shared library.
