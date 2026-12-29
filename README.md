# Butos - a small POSIX-like operating system for i386

<img src="book/public/mascot.png" alt="The mascot of butos: a reindeer with a red scarf" width="180" align="right">

Butos started as a bare metal program and is now a small Unix-like operating system for 32-bit x86, booted from a raw disk image in QEMU. It is written from scratch: bootloader, kernel, C library, shell and userland. The one exception is the C compiler, a vendored port of TinyCC. Butos can build programs inside itself, and it can build its own compiler.

![image](https://user-images.githubusercontent.com/71092108/207573430-31ec90b7-d47c-4c58-ac28-358f6acdce79.png)

**[How butos works](https://francescolfm.github.io/butos/)** is a book that explains it from the first sector of the disk to the desktop, in English and [Italian](https://francescolfm.github.io/butos/it/).

## What it has

- **Kernel** (`src/`):
  - Processes and scheduling: higher-half kernel; ring 3 processes, each with its own address space; preemptive round-robin scheduler; threads with futexes and thread local storage; `fork`/`execve`/`waitpid` (also runs `#!` scripts); process groups and sessions.
  - Signals: POSIX signals with handlers, plus job control.
  - Memory and CPU: copy-on-write `fork`, `brk`/`mmap`, files and memory shared among processes; FPU/SSE in user space.
- **Filesystems**: a VFS with a mount table:
  - ext2, the root: links, sparse files, every permission (`doc/ext2.md`).
  - FAT32 with long file names, rename, truncate and timestamps.
  - tmpfs on `/tmp`.
  - devfs: `/dev/null`, `zero`, `random`, `console`, `tty`, `ttyS0`, `ptmx`, `pts/<n>`, `hda`...
  - procfs: `/proc/<pid>`, `meminfo`, `mounts`...
- **Terminal**: termios ttys on the VGA console and COM1. They have a line discipline, Ctrl+C/Ctrl+Z, pseudo terminals, and a VT100/ANSI emulator on the VGA text screen.
- **Network**: TCP/IP over an Intel 8254x (e1000) card: ARP, IPv4, ICMP, UDP, TCP, configured by DHCP; BSD sockets, `AF_UNIX` included (with descriptor passing). DNS resolver in the libc. Tools: `ifconfig route ping dhcpc host nc wget httpd telnetd`; `wget` also speaks HTTPS (TLS 1.2/1.3, `doc/tls.md`).
- **Video** (`doc/video.md`): `/dev/fb0` with the interface of Linux frame buffers, on QEMU and VirtualBox cards and on any card with a VESA BIOS; the console is drawn on it, `fbset` changes the mode.
- **Input** (`doc/input.md`): PS/2 and USB keyboards, mice and tablets in `/dev/input`, with the interface of Linux evdev.
- **USB** (`doc/usb.md`): UHCI, OHCI, EHCI and xHCI controllers, hubs, disks (`/dev/sda`), devices plugged in and out at any time. It can start from a USB stick, on computers with a BIOS.
- **X Window System** (`doc/xorg.md`): `make xorg` builds the `Xfbdev` server, `twm`, `xterm`, `xclock` and `xeyes`; `startx` starts them.
- **Xfce 4.12** (`doc/xfce.md`): `make xfce` builds the desktop with GTK 2, all it needs and its applications: web browser (NetSurf), mail (Sylpheed), text editor, image viewer, archives, calendar, task manager, screen lock... `startxfce4` starts it.
- **Users** (`doc/users.md`): owners, groups and permission bits on every filesystem (FAT32 included), set-user-ID programs, hashed passwords; `login su sudo visudo passwd adduser useradd`...
- **libc** (`userland/libc/`): C99 plus a large POSIX subset, written from scratch. It covers stdio, printf/scanf with correctly rounded floats, malloc, signals, threads (pthreads, semaphores, `__thread`), setjmp, time, termios, dirent, regex, glob, getopt and an x87 libm. See `doc/libc.md`.
- **Shared libraries** (`doc/dynlink.md`): dynamic linker, `dlopen`, position independent programs; code is in memory once for all the processes.
- **Userland** (`userland/`):
  - `/bin/sh`: a POSIX shell with job control and line editing (`doc/shell.md`).
  - `/sbin/init`.
  - The coreutils: `ls cat cp mv rm mkdir test date wc head tail chmod stat seq` and more.
  - Text tools: `grep sed sort uniq cut tr diff cmp od hexdump more find xargs expr` and more.
  - System tools: `ps kill stty df du free mount lsblk lscpu lspci dmesg uname reboot` and more.
  - `make`.
  - The full-screen editor `texted`, with syntax highlighting (C, shell, assembly), and `gtexted`, the same in a window; both can open a terminal below the text.
- **Native C compiler**: `tcc` (also `cc`, `c99`, `ar`) runs inside butos, links against the butos libc, and supports `-run` (`doc/tcc.md`).

Design and ABI are described in `doc/design.md`. The syscall numbers and shared structures are in `include/uapi/butos/`.

## Build

### Requirements
**Linux**: gcc with 32-bit support (`lib32-glibc`), `qemu`, `python3`; `dosfstools` and `e2fsprogs` for the tests.

**macOS**: an `i686-elf` cross toolchain is used automatically:
```
> brew install i686-elf-gcc dosfstools qemu gdb
```
`make test` checks the disk with `e2fsck`, if it finds it: `ports/port build e2fsck`.

Override the toolchain prefix with `make CROSS=<prefix>` (see `toolchain.mk`).

### Compile and run
```
> make            # bootloader, kernel, libc, userland, tcc -> qemu/vhdd.img
> make run        # boot in QEMU (console also on the terminal through -serial stdio)
                  # make run FWD="tcp:127.0.0.1:8080-:80" forwards port 8080 of the host to port 80
                  # make run RES=1920x1080 chooses the size of the screen, FULL=1 is full screen
                  # make run USB=xhci adds a USB keyboard and tablet
> make vnc        # same, with a VNC display
> make test       # headless test suite: boots twice, checks the results and runs fsck
> make test-usb   # USB drivers on every controller QEMU emulates
> make debug      # QEMU + gdb (scripts/butos.gdb)
> make clean
```
`make` writes the whole disk image again, with it what was saved inside butos.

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
│   ├── fs/             VFS, ext2, FAT32, tmpfs, devfs, procfs, pipes
│   ├── drivers/        VGA, frame buffers (video/), VT emulator, keyboard, tty, serial, ATA, RTC, PCI
│   ├── sys/            system call table and handlers
│   └── libs/           kernel string/print/klog
├── include/uapi/butos/ ABI headers shared by kernel and libc
├── userland/           libc, init, sh, coreutils, text, sys, net, auth (login, sudo...), devel (make, tcc...), texted
├── ports/tinycc/       vendored TinyCC with the butos patches
├── ports/mbedtls/      vendored Mbed TLS, linked into wget
├── ports/port          builds other third party software from ports/recipes/ (doc/ports.md)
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

## License

Butos, its book and its mascot are under the [MIT license](LICENSE). What other people wrote keeps its own:

| What | License |
|---|---|
| TinyCC (`ports/tinycc/src`, and the patches next to it) | LGPL 2.1 |
| Mbed TLS (`ports/mbedtls/src`) | Apache 2.0, or GPL 2.0 or later |
| Mozilla's certificate authorities (`rootfs/etc/ssl/cert.pem`) | MPL 2.0 |
| Programs built by `ports/port` (X, GTK, Xfce...), and the patches in `ports/recipes/` | that of each program; their sources aren't in the repository |
