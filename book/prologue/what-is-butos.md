# What butos is

Butos is a Unix-like operating system for 32-bit x86 machines. It has a kernel, a C library, a shell, the usual commands, a network stack, users with passwords, and enough of what Unix programs expect to run the X Window System and the Xfce desktop.

It started as a "bare metal" program that printed characters on the screen. Today, on the same disk image, you can log in, write a C program, compile it, run it, and open a web page.

<Shot src="login.png" alt="The butos console after the login of root, with the output of some commands">The console after the first login.</Shot>

## Why read it

Production kernels are hard to read because they have to run on everything. Linux supports dozens of architectures and thousands of devices; the ideas are there, but under many layers of generality. Butos supports one kind of machine, one processor at a time, and leaves out what it doesn't need. When you look for the place where a page fault is resolved, there is one function, and it fits on the screen.

It isn't a toy in the other sense, though. The interfaces are the real ones: POSIX system calls, the ext2 format on disk, the frame buffer and input interfaces of Linux. That is why programs written by people who never heard of butos can run on it.

## What is ours and what isn't

| Written for butos | Written by others |
|---|---|
| boot loader, kernel | |
| C library, dynamic linker | libgcc (64-bit arithmetic) |
| init, shell, editor, commands, `make` | TinyCC, the compiler inside the system |
| DHCP, DNS, HTTP clients and servers | Mbed TLS, the cryptography of HTTPS |
| | X server, GTK, Xfce and its applications |

What is missing from this table is the toolchain: butos is built on Linux or macOS with GCC and binutils.

## How the book is made

The book goes from the bottom up. Each part needs only the ones before it:

1. **Power on**: from the firmware to the first line of C.
2. **Memory**: who owns each page, and how every process gets 3 GiB of its own.
3. **Processes**: running more things than there are processors.
4. **Files**: from sectors to paths.
5. **Devices**: terminals, screen, keyboard, USB.
6. **Network**: from the card to a web page.
7. **Programs**: the library, the linker, the shell, the compiler.
8. **Desktop**: what it took to run software made for Linux.

You should know C. You don't need to know how kernels work: every chapter explains the problem first, then the general idea, then what butos does. The excerpts are the real code of the repository; the path above each one opens the file on GitHub. Three dots mean that some lines were left out.

At the end of a chapter, **Try it** has something to run inside butos or in the debugger. The next chapter tells you how to get there.
