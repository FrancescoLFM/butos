# Butos - a small POSIX-like operating system for i386

Butos started as a bare metal program and is now a small Unix-like operating system for 32-bit x86, booted from a raw disk image in QEMU. It is written from scratch: bootloader, kernel, C library, shell and userland. The one exception is the C compiler, a vendored port of TinyCC. Butos can build programs inside itself, and it can build its own compiler.

![image](https://user-images.githubusercontent.com/71092108/207573430-31ec90b7-d47c-4c58-ac28-358f6acdce79.png)

## What it has

- **Kernel** (`src/`):
  - Processes and scheduling: higher-half kernel; ring 3 processes, each with its own address space; preemptive round-robin scheduler; `fork`/`execve`/`waitpid` (also runs `#!` scripts); process groups and sessions.
  - Signals: POSIX signals with handlers, plus job control.
  - Memory and CPU: `brk`/`mmap`; FPU/SSE in user space.
- **Filesystems**: a VFS with a mount table:
  - FAT32 with long file names, rename, truncate and timestamps.
  - tmpfs on `/tmp`.
  - devfs: `/dev/null`, `zero`, `random`, `console`, `tty`, `ttyS0`, `ptmx`, `pts/<n>`, `hda`...
  - procfs: `/proc/<pid>`, `meminfo`, `mounts`...
- **Terminal**: termios ttys on the VGA console and COM1. They have a line discipline, Ctrl+C/Ctrl+Z, pseudo terminals, and a VT100/ANSI emulator on the VGA text screen.
- **Network**: TCP/IP over an Intel 8254x (e1000) card: ARP, IPv4, ICMP, UDP, TCP, configured by DHCP; BSD sockets, `AF_UNIX` included (with descriptor passing). DNS resolver in the libc. Tools: `ifconfig route ping dhcpc host nc wget httpd telnetd`; `wget` also speaks HTTPS (TLS 1.2/1.3, `doc/tls.md`).
- **Users** (`doc/users.md`): owners, groups and permission bits on every filesystem (FAT32 included), set-user-ID programs, hashed passwords; `login su sudo visudo passwd adduser useradd`...
- **libc** (`userland/libc/`): C99 plus a large POSIX subset, written from scratch. It covers stdio, printf/scanf with correctly rounded floats, malloc, signals, setjmp, time, termios, dirent, regex, glob, getopt and an x87 libm. See `doc/libc.md`.
- **Userland** (`userland/`):
  - `/bin/sh`: a POSIX shell with job control and line editing (`doc/shell.md`).
  - `/sbin/init`.
  - The coreutils: `ls cat cp mv rm mkdir test date wc head tail chmod stat seq` and more.
  - Text tools: `grep sed sort uniq cut tr diff cmp od hexdump more find xargs expr` and more.
  - System tools: `ps kill stty df du free mount lsblk lscpu dmesg uname reboot` and more.
  - `make`.
  - The full-screen editor `texted`.
- **Native C compiler**: `tcc` (also `cc`, `c99`, `ar`) runs inside butos, links against the butos libc, and supports `-run` (`doc/tcc.md`).

Design and ABI are described in `doc/design.md`. The syscall numbers and shared structures are in `include/uapi/butos/`.

## Build

### Requirements
**Linux**: gcc with 32-bit support (`lib32-glibc`), `qemu`, `dosfstools`, `mtools`.

**macOS**: an `i686-elf` cross toolchain is used automatically:
```
> brew install i686-elf-gcc dosfstools mtools qemu gdb
```
Override the toolchain prefix with `make CROSS=<prefix>` (see `toolchain.mk`).

### Compile and run
```
> make            # bootloader, kernel, libc, userland, tcc -> qemu/vhdd.img
> make run        # boot in QEMU (console also on the terminal through -serial stdio)
                  # make run FWD="tcp:127.0.0.1:8080-:80" forwards port 8080 of the host to port 80
> make vnc        # same, with a VNC display
> make test       # headless test suite: boots twice, checks the results and runs fsck.fat
> make debug      # QEMU + gdb (scripts/butos.gdb)
> make clean
```
Log in as `root`: at first there is no password (`passwd` sets one, `adduser name` makes a user, `doc/users.md`). Try `ls -l /bin`, `ps -ef`, `cat /proc/meminfo`, `texted hello.c`, `cc -o hello hello.c && ./hello`.

## Project structure

```
butos/
├── init/               MBR and real-mode loader
├── src/                kernel
│   ├── arch/           GDT/TSS, IDT, PIC, PIT, FPU, context switch, user copies
│   ├── boot/           second stage: paging, jump to the higher-half kernel
│   ├── mm/             frame allocator, kernel heap, address spaces
│   ├── proc/           processes, scheduler, signals, ELF exec
│   ├── fs/             VFS, FAT32, tmpfs, devfs, procfs, pipes
│   ├── drivers/        VGA + VT emulator, keyboard, tty, serial, ATA, RTC, PCI
│   ├── sys/            system call table and handlers
│   └── libs/           kernel string/print/klog
├── include/uapi/butos/ ABI headers shared by kernel and libc
├── userland/           libc, init, sh, coreutils, text, sys, net, auth (login, sudo...), devel (make, tcc...), texted
├── ports/tinycc/       vendored TinyCC with the butos patches
├── ports/mbedtls/      vendored Mbed TLS, linked into wget
├── rootfs/             files copied as-is onto the partition (/etc...)
├── tests/              test suites run by `make test`
├── scripts/            test runner, compile_commands.json, keyboard layouts, gdb
└── doc/                design and per-component documentation
```

Adding a program: create `userland/<group>/<name>/makefile` with
```
PROG = name
include ../../mk/prog.mk
```
and it is built and installed into the image automatically (`doc/libc.md`).
