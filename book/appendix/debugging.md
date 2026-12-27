# Debugging and testing

## When the kernel stops

An error that the kernel can't recover from is a *panic*: it prints what happened, the registers and the chain of function calls, on the screen and on the serial port, and stops. The numbers are addresses in the kernel. To know which function they belong to, on the host:

```sh
i686-elf-addr2line -f -e src/butos 0xc0112a40
```

(On Linux the command is simply `addr2line`.)

## With gdb

```sh
make -C src clean && make -C src OPT=-O0
make
make debug
```

The first line compiles the kernel without optimizations, so that the debugger can follow it line by line. `make debug` starts QEMU stopped and connects `gdb`, which stops at `kmain`. Some useful commands:

```text
(gdb) break vmm_handle_fault
(gdb) continue
(gdb) backtrace
(gdb) print *current
(gdb) print *current_thread->tf
```

::: warning
`make debug` ends every QEMU running on your machine when you leave, not only its own.
:::

## Printing

`printk` in the kernel, `printf` in programs: it remains the most used tool. The messages of the kernel can be read again with `dmesg`. Everything that is printed on the console is also on the serial port, that is in the terminal where you started `make run`: from there you can copy it, or save it in a file.

## The tests

```sh
make test
```

This builds an image with the test programs, boots it twice without a window, runs them all, and checks the partitions at the end. There are more than 150 programs, in groups:

| Group | What it tests |
|---|---|
| `kernel` | system calls, called directly, without a library |
| `fs` | file systems: they fill the disk, delete open files, compare with a copy in memory |
| `libc`, `libcso` | the C library, static and shared |
| `sh`, `coreutils`, `text`, `sys`, `make` | shell and commands |
| `net` | the network, on a loopback that loses packets |
| `auth` | users, `su`, `sudo`, and attempts to get around them |
| `dl` | dynamic linker |
| `tcc` | the compiler, which compiles itself |

Why twice? Because what the first boot wrote has to be found by the second. And in the second, keyboard and mouse are USB.

The log is in `build/test.log`. A test is a program that ends with 0 if all went well, so adding one is easy: a file in `tests/`, in the directory of its group.

```sh
make test-usb               # USB controllers, one by one
make -C userland/libc hosttest      # parts of the library, on the host
```

## This book

The excerpts of code are checked against the sources: `make book` fails if one of them no longer matches, if a file mentioned here has been removed, or if the two languages have diverged. The book is updated with the code, or it isn't published.

## Sources

`src/arch/panic.c`, `scripts/run_tests.sh`, `scripts/test_usb.py`, `scripts/check_book.py`
