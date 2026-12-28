# Butos target design (POSIX overhaul)

This is the contract every part of the overhaul builds against. The ABI
headers in `include/uapi/butos/` are the single source of truth for numbers
and structures; this file explains how they are used.

## Repository layout

```
init/                 MBR + real-mode loader (unchanged in principle)
src/                  kernel, includes rooted at src/ plus include/uapi (<butos/...>)
  arch/               gdt.c (with TSS), idt.c, isr.s, pic.c, pit.c, fpu.c, context.s
  mm/                 pmm.c, vmm.c, vmobj.c, kheap.c
  proc/               proc.c, sched.c, signal.c, exec.c, futex.c
  fs/                 vfs.c, namei.c, file.c, pipe.c, ext2/, fat32/, procfs.c, devfs.c, tmpfs.c
  drivers/            vga, console (ANSI), tty (termios), keyboard, serial, rtc, ata, pci
  sys/                syscall.c (dispatch table) + sys_proc.c, sys_fs.c, sys_mm.c, ...
  libs/               kernel-only string, print (printk -> klog ring + serial), queue
include/uapi/butos/   ABI headers shared by kernel and libc (installed to /usr/include/butos)
userland/
  libc/               include/, src/, crt/ -> libc.so.1, libc.a, libm.a, crt1.o, crti.o, crtn.o
  mk/                 prog.mk (generic program rules), user.ld (linker script of static programs)
  <group>/<prog>/     programs (one dir each, a 2-line makefile including prog.mk)
rootfs/               static files copied as-is to the partition (etc/rc, etc/profile...)
ports/tinycc/         vendored TinyCC + butos patches
ports/mbedtls/        vendored Mbed TLS, linked into wget (doc/tls.md)
tests/                rc.test, run.sh, kernel/, libc/, fs/, sh/, prog/, tcc/
build/sysroot/        staging tree that `make root` turns into the ext2 partition
```

Build products are installed into `build/sysroot/<path>` (e.g. `build/sysroot/bin/ls`);
the top-level makefile makes the root partition of it with `scripts/mkext2.py`.
Tests are built into `build/tests/` and copied to `/test` only on the test image.

## Physical memory

* `mm/memmap.c`: the map of the BIOS (INT 15h, E820), left at 0x1000 by `init.s`; without
  it the size from CMOS (0x34/0x35, only of QEMU). Usable RAM is capped at 768 MiB (direct map size).
* `mm/pmm.c`: bitmap of 4 KiB frames. Reserved: 0-1 MiB (BIOS, VGA, boot), the kernel
  image, the bitmap itself. API: `pmm_alloc()`, `pmm_alloc_contig(n)`, `pmm_free(p)`,
  `pmm_free_contig(p, n)`, counters for `/proc/meminfo`.

## Virtual memory

| range                     | use                                                     |
|---------------------------|---------------------------------------------------------|
| 0x00000000-0x003FFFFF     | never mapped (NULL guard)                               |
| 0x00400000-0xBFFFFFFF     | user: programs link at 0x08048000 (userland/mk/user.ld) |
|   after .bss              | brk heap, grows up                                      |
|   below 0xB0000000        | mmap area, grows down                                   |
|   0xBFFFF000 down         | user stack, grows on fault up to 8 MiB                  |
| 0xC0000000-0xEFFFFFFF     | kernel direct map: virt = phys + 0xC0000000             |
| 0xF0000000-0xFFBFFFFF     | device registers and video memory                       |

* The kernel is loaded at physical 0x100000 and linked at **0xC0100000**. Stage 2
  (`src/boot/startk.c`) identity maps and direct maps the first 16 MiB, then jumps to
  0xC0100000. The kernel then direct maps all usable RAM with 4 MiB PSE global pages.
* Kernel PDEs (768-1023) are identical in every page directory (copied at creation;
  the direct map never changes after boot, so no sync is needed).
* `phys_to_virt(p)` / `virt_to_phys(v)` are plain additions.
* `mm/kheap.c`: `kalloc/kcalloc/krealloc/kfree/aligned_kalloc` (same names as before),
  first-fit free list with coalescing on arenas taken from `pmm_alloc_contig`.
* User pages carry the U bit; W only for writable segments, heap, stack, mmap.
* Page fault in user mode: grow the stack if the address is just below it, otherwise
  SIGSEGV. Page fault in kernel mode on a user address during copy_{to,from}_user:
  return -EFAULT (exception fixup table). Any other kernel fault: panic with registers
  and a frame-pointer backtrace.

## CPU

* `arch/gdt.c`: kernel code 0x08, kernel data 0x10, user code 0x1B, user data 0x23,
  TSS 0x28. TSS.esp0 = top of the current process kernel stack.
* IDT: exceptions 0-31, IRQs 32-47 (PIC remapped), `int $0x80` gate with DPL 3.
* PIT channel 0 at 100 Hz (`BUTOS_HZ`): tick counter, sleep timeouts, alarm, preemption.
* FPU/SSE enabled (CR0.MP, CR0.NE, clear CR0.EM, CR4.OSFXSR/OSXMMEXCPT); every process
  has a 512-byte FXSAVE area saved/restored on context switch. The kernel itself is
  still built with `-mgeneral-regs-only`.
* CMOS RTC (`drivers/rtc.c`) gives the boot time; CLOCK_REALTIME = boot time + ticks.

## Processes

* `struct process`: pid, ppid, pgid, sid, state (RUNNING, READY, SLEEPING, STOPPED,
  ZOMBIE), exit status, page directory, brk/mmap/stack bounds, fd table, cwd,
  umask, signal state (handlers, mask, pending), 16 KiB kernel stack, saved context,
  FPU area, children, `struct wait_queue` for waitpid, name/argv for /proc.
* Single CPU. The kernel is not preemptible: a process switches only when it blocks
  (`wait_queue_sleep`) or on return to user mode with `need_resched` set (timer).
* `wait_queue_sleep(wq)` / `wait_queue_wake(wq)`; sleeps are interruptible by signals
  (return -EINTR, or restart with SA_RESTART).
* `pid 1` is `/sbin/init`; orphans are reparented to it. If init dies, panic.
* `fork` copies the address space (copy-on-write), shares open files.
* `execve` loads i386 ELF files, ET_EXEC or ET_DYN, and their interpreter, closes O_CLOEXEC descriptors, resets
  caught signals to default. Programs starting with `#!` run the named interpreter
  with the script path as argument (`#!/bin/sh` scripts).

### Initial user stack (System V i386)

```
esp ->  argc
        argv[0] ... argv[argc-1], NULL
        envp[0] ... NULL
        auxv: AT_PAGESZ(6)=4096, AT_ENTRY(9)=entry, AT_NULL(0)=0
        ... argument and environment strings
```
All general registers are 0 at `_start` (EDX = 0: no atexit function).

### Signals

Delivered on return to user mode. Default actions as POSIX (terminate, core =
terminate with 0x80 in the status, ignore, stop, continue). A caught signal pushes
a kernel-private frame on the user stack: return address = `sa_restorer`, the signal
number (the handler's argument), then the saved user registers, FPU state and old
mask. The restorer issues `SYS_sigreturn`. The libc always installs handlers with
`SA_RESTORER` and its own restorer. SIGKILL/SIGSTOP can't be caught or blocked.

## Files

* Per-process table of `OPEN_MAX` (256) slots: `struct file *` + close-on-exec flag.
* `struct file` (open file description, shared by dup/fork): refcount, flags (O_*),
  offset, `struct vnode *` (or a pipe/tty/device), `const struct file_ops *`
  (read, write, lseek, ioctl, poll, getdents, stat, close).
* VFS: mount table (`/` ext2, `/proc` procfs, `/dev` devfs, `/tmp` tmpfs), path
  lookup with `.`, `..` and mount points, vnode cache keyed by (fs, inode number).
* FAT32 supports long file names (read and write), rename, truncate, timestamps.
  Mode is synthesized: directories 0755, files 0755 (0555 if read-only attribute).
  Files have an owner, a group and all the permission bits (doc/users.md).
* Standard streams: init opens `/dev/console` as fd 0, 1, 2; children inherit them.

## Terminal

* `/dev/console` (VGA + PS/2 keyboard, mirrored to COM1, input also from COM1) and
  `/dev/ttyS0` are ttys with termios (Linux values in `<butos/termios.h>`): canonical
  mode with editing, ECHO, ISIG (Ctrl+C SIGINT, Ctrl+\ SIGQUIT, Ctrl+Z SIGTSTP to
  the foreground process group), Ctrl+D EOF, raw mode with VMIN/VTIME.
* VGA output interprets ANSI/VT100: CSI cursor movement (A B C D E F G H f d),
  erase (J K with 0/1/2), insert/delete (L M @ P), SGR colors (30-37, 40-47, 90-97,
  100-107, 38/48;5 and 38/48;2 mapped to 16 colors, 1, 7, 0), DECSC/DECRC and CSI s/u,
  `?25h/l`, cursor position reports. Bell ignored. 80x25 on the VGA text screen, as
  many 8x16 cells as fit on a frame buffer (doc/video.md).
* The keyboard sends VT100/xterm sequences (arrows, Home, End, PgUp, PgDn, Ins, Del,
  F1-F12), DEL for Backspace, control codes for Ctrl+key.
* Keymaps through `ioctl(fd, KDSETKEYMAP, "us")`.

## System calls

Numbers in `<butos/syscall.h>`, raw helpers in `<butos/syscall_raw.h>`. EAX number,
arguments EBX ECX EDX ESI EDI EBP, result in EAX, `-errno` on failure. The kernel
validates every user pointer (must lie in user space; faults become -EFAULT). The
dispatch table lives in `src/sys/syscall.c`; unimplemented entries return -ENOSYS.

## Tests

`make test` boots `qemu/test.img` headless (`scripts/run_tests.sh`). `/etc/rc` is
`tests/rc.test`, which runs `/test/run.sh` (or the ELF runner `/test/run` while there
is no shell). Every test prints `PASS <name>` or `FAIL <name>: reason` on stdout,
which is the console, mirrored to the serial port. The runner ends with
`ALL TESTS PASSED` or `TESTS FAILED` and calls `reboot(BUTOS_RB_TEST_EXIT, failed)`.
The harness boots twice (persistence checks) and runs `fsck.fat -n` on the partition.

## Kernel core: implementation status and deviations

What the kernel implements today (kernel-core phase) where it differs from or
details the contract above:

* Source layout: no `proc/wait.c` (wait/exit live in `proc/proc.c`), user copy primitives in `arch/uaccess.c` +
  `arch/usercopy.s`, panic/backtrace in `arch/panic.c`. Wait queues are
  `sleep_on(wq, timeout_ticks)` (returns 0, -EINTR or -ETIMEDOUT) and
  `wake_up(wq)` in `proc/sched.c`. `src/entry.s` is the kernel entry (`_start` at
  0xC0100000, clears .bss, boot stack, calls `kmain`); the boot context becomes the
  idle process (pid 0, never in the process list).
* Signal sets: bit `sig - 1` (`BUTOS_SIGMASK(sig)` added to `<butos/signal.h>`).
  `SA_SIGINFO` handlers get a `siginfo_t` and a `struct butos_sigcontext` (the registers,
  not a `ucontext_t`), restored from there by sigreturn; signals are not queued.
  `SA_ONSTACK` is ignored.
* Signal frame (kernel private): `[sa_restorer][sig][info *][context *][magic][old mask][saved regs][info]
  [8-byte trampoline][512-byte FXSAVE area]`. The handler returns into
  `sa_restorer`, which must issue `SYS_sigreturn` with ESP either just past the return
  address (plain `mov $44,%eax; int $0x80`) or one more word up (restorer that pops
  first); the kernel checks the magic at both places. Without `SA_RESTORER` the
  return address points at the trampoline copied into the frame. The saved EFLAGS
  are sanitized (IOPL 0, IF set).
* `fork` is copy-on-write: frames are counted (`pmm_ref`), pages of private regions
  become read-only on both sides, and the first write copies them, or takes them back if nobody
  else has them anymore. Heap, anonymous mmap and stack pages are allocated on first touch;
  ELF segments are mapped from the file, read at the first touch (`doc/dynlink.md`).
* `mmap` of a file maps its pages (`mm/vmobj.c`), loaded at the first touch: `MAP_SHARED`
  writes are seen by every other mapping and by `read` at once, and reach the disk with
  `msync`, `fsync`, `sync` or the last `munmap`; `MAP_PRIVATE` copies the pages it writes.
  Past the end of the file: SIGBUS. `MAP_SHARED | MAP_ANONYMOUS` is shared with the
  children. There is no page cache for files that nobody maps. `mprotect(PROT_NONE)` denies new faults, but pages
  already mapped stay readable (i386 without PAE has no non-readable present page).
  Devices with memory (`file_ops.mmap`: `/dev/fb0`) are really shared, only `MAP_SHARED`,
  write-combining (PAT entry 1), and kept by `fork`.
* Threads (`<butos/thread.h>`): `struct process` has what POSIX gives to a process, `struct
  thread` (kernel stack, registers, FPU, signal mask, wait) the rest; the scheduler deals in
  threads. `thread_create`, `thread_exit`, `set_tls` (segment 0x33, for %gs), `tkill`, `gettid`,
  `futex` (wait with an absolute deadline, wake; words in shared memory work among
  processes). `execve` and `exit` end the other threads. `fork` copies only the calling one.
  An open file used by a system call survives a `close` by another thread (`fd_get`).
* Kernel threads (`kthread_create`): processes without a pid, not in `/proc`. Only `usb`, so far.
* PCI interrupt lines may be shared: `irq_set_handler` adds a handler, all of them are called.
* USB (doc/usb.md): UHCI, OHCI, EHCI, xHCI, hubs, HID keyboards, mice and tablets.
* The auxiliary vector carries AT_PHDR, AT_PHENT, AT_PHNUM, AT_PAGESZ, AT_ENTRY,
  AT_BASE (with an interpreter), AT_UID, AT_EUID, AT_GID, AT_EGID, AT_SECURE, AT_EXECFN, AT_NULL.
* `execve` maps the pages of the file, shared until they are written, and gives ETXTBSY to who
  opens a running program for writing. PIE programs go at 0x08000000, the dynamic linker with
  the mappings (doc/dynlink.md).
* VFS (`fs/vfs.c`, `fs/namei.c`): refcounted vnodes cached by (mount, inode
  number), mount table with `/` (the first ext2 or FAT32 partition of the boot disk),
  `/dev` (devfs), `/proc` (procfs), `/tmp` and `/run` (tmpfs); `mount(2)` accepts `tmpfs`,
  `procfs`/`proc`, `devfs`, `ext2` and `fat32`/`vfat` (one mount per block device);
  `umount` fails with EBUSY while files, working directories or sub-mounts are in
  use. Path walks follow symlinks (ELOOP after 16) and cross mount points both
  ways. The working directory is a vnode reference; `getcwd` rebuilds the path by
  walking `..` and searching each parent's entries. `rename` is atomic per filesystem
  and fails with EXDEV across mounts; `rmdir` of a mount point or of a process's
  working directory gives EBUSY. Files can be unlinked while open. Permissions
  are checked in `vfs.c` and `namei.c`, never by the filesystems; writing on read-only mounts
  gives EROFS; `exec` needs an execute bit (EACCES), not to read the file.
* ext2: doc/ext2.md.
* FAT32: long file names (read and write, UTF-8 at the system call boundary,
  case-preserving, case-insensitive lookup, `NAME~N` aliases, 255 characters), rename,
  truncate (holes are zero-filled clusters), modification/creation/access dates from
  the RTC (access dates have a one day resolution), statvfs. Inode numbers: a
  directory's first cluster, or the position of a file's short entry (so a renamed
  file changes inode number). Mode and owner are kept in the creation time (`fat32.h`),
  with the read-only attribute following `S_IWUSR`; `link`/`symlink` give EPERM. Writes go
  through a 2 MiB sector cache, synced on metadata changes, on the close of a written
  file, on `fsync`/`sync` and at reboot.
* tmpfs: regular files (sparse 4 KiB pages), directories, hard and symbolic links,
  permissions and timestamps, limited to half of the RAM.
* devfs: `null zero full random urandom console tty ttyS0 ptmx fb0 input/{keyboard,mouse,event<n>} hda hda<N>`, `pts/<n>` and the links
  `fd stdin stdout stderr` into `/proc/self/fd`; nothing can be created, owners and modes
  last until the reboot (those of a pty as long as it), utime is ignored. `random` and `urandom` are the same ChaCha20
  generator, fit for keys (sources in doc/tls.md). Block devices are read/write by sector
  with no cache coherence with a mounted filesystem.
* procfs: `self`, `<pid>/{status,stat,cmdline,cwd,fd/<n>}`, `meminfo`, `stat` (processor time), `uptime`,
  `loadavg` (averages always 0.00), `mounts`, `partitions`, `cpuinfo`, `version`,
  `filesystems`, `usb`. Files are snapshots taken at open; `cwd` and `fd/<n>` are magic links
  (opening `fd/<n>` reopens the file, even after unlink, or shares the pipe).
* Terminals (`drivers/tty.c`): `/dev/console` (VGA through the VT emulator plus COM1;
  input from the keyboard, and from COM1 while `/dev/ttyS0` is closed) and
  `/dev/ttyS0` (COM1). termios as in the Terminal section, plus TOSTOP, NOFLSH,
  IEXTEN (VWERASE, VLNEXT); IXON only drops VSTART/VSTOP (no flow control). Output is
  synchronous (TCSETSW = TCSETS, TIOCOUTQ is 0); speeds are stored and ignored. A
  session leader without a controlling terminal acquires the tty it opens unless
  O_NOCTTY (never pid 1); `TIOCSCTTY` with argument 1 steals it from another session.
  When the session leader exits, its foreground group gets SIGHUP + SIGCONT and the
  tty is free again. `TIOCSWINSZ` sends SIGWINCH.
* Pseudo terminals (`drivers/pty.c`), up to 64: `/dev/ptmx` and `/dev/pts/<n>`. The slave
  is a tty, locked until `TIOCSPTLCK` like on Linux; what it writes waits in a 64 KiB
  ring and writers block when it's full (echo that doesn't fit is lost). Reading the
  master gives EIO once every slave descriptor is closed; closing the master hangs the
  slave up (SIGHUP + SIGCONT to the session leader and the foreground group, reads give
  end of file, writes EIO). No packet mode.
* inotify (`fs/inotify.c`), the interface of Linux: watches are on vnodes, so on every filesystem;
  up to 8192 in the system and 4096 events waiting in an instance. Events on a file reach who
  watches its directory if it is still there with the name it was opened with; writes
  through a shared `mmap` give none. A watch doesn't keep a filesystem busy.
* Disk (`drivers/ata.c`): bus master DMA, waited for by polling, on IDE controllers that have it
  (PIIX3 and the like); otherwise PIO. One disk: the first found on the two channels of the IDE
  controllers (`fs/disk.c`), which may be any function of a PCI device. DMA is tried at boot
  against PIO, since two controllers can be set to the same ports.
* `getrandom` never waits: the generator is seeded at boot.
* Pipes: 64 KiB ring, writes up to PIPE_BUF (4096) are atomic, SIGPIPE/-EPIPE.
* Sockets (`net/`): AF_UNIX (stream, datagram, `socketpair`, names in tmpfs or ext2, since FAT32
  has no socket files, or in the abstract namespace) and AF_INET (stream, datagram, raw). `poll`,
  `readv`/`writev`, `O_NONBLOCK`, SO_RCVTIMEO/SO_SNDTIMEO, SO_REUSEADDR, SO_BROADCAST,
  SO_KEEPALIVE, SO_BINDTODEVICE, SO_ERROR work; SO_LINGER only with a zero time (reset);
  SO_SNDBUF and the RCVBUF of streams are fixed at 64 KiB. No MSG_OOB, no IPv6.
* `SO_PEERCRED` (AF_UNIX streams): process and effective ids of the other side when it called
  `connect`, `listen` or `socketpair`.
* SCM_RIGHTS (the only control message, AF_UNIX only): up to 64 descriptors in a message and
  1024 in transit in the system (ETOOMANYREFS). On a stream they are received with the
  first byte they were sent with, and a read never joins data sent with different ones.
  Sockets that are only reachable from each other's queues are found by a mark and sweep
  (`unix_gc`) whenever an AF_UNIX socket is closed.
* Users (doc/users.md): real, effective and saved ids and up to 32 supplementary groups for
  each process (`proc/cred.c`), checked by the VFS (`vfs_permission`), `kill` and the
  privileged system calls. Effective uid 0 may do everything: there are no capabilities.
  Set-id programs work (not from `/tmp` and `/run`, mounted nosuid). A process that changed
  identity without exec is closed to its new user (`/proc/<pid>/{fd,cwd}`).
* `TIOCVHANGUP` (root only) revokes every open descriptor of a terminal: `login` uses it so
  that nothing left behind by the previous user reads the next password.
* `telnetd` runs `/bin/login`: only users with a password, not root, and in clear text. Never
  started by the system.
* IPv4: loopback and one Ethernet driver (Intel 8254x, `eth0`), ARP, static routes,
  fragmentation and reassembly, ICMP echo and errors. No forwarding, no multicast.
* TCP: RFC 9293 with NewReno congestion control, RFC 6298 retransmission timer (200 ms
  to 60 s), Nagle, delayed ACKs (40 ms), zero window probes, keepalive, out of order
  queue, TIME_WAIT of 60 s. No window scaling (64 KiB in flight at most), SACK,
  timestamps, urgent data or SYN cookies. Initial sequence numbers and ports come from
  the generator of `/dev/random`.
* Names (libc): `/etc/hosts`, then DNS over UDP with a random port and identifier, over TCP
  for truncated answers; `search`, `ndots`, `timeout` and `attempts` of `/etc/resolv.conf`.
  A records only, no cache, no DNSSEC. `localhost` never leaves the machine.
* `/proc/net/{dev,route,arp,tcp,udp,raw,unix}`. `SIOCSIFNETEM` is a butos extension:
  percentages of packets an interface loses and delays, to test TCP.
* `printk` writes to the klog ring (`SYS_klog`) and to the console. A kernel panic
  prints registers and a backtrace, then exits QEMU through isa-debug-exit (status
  0x7f, QEMU exit code 255) or halts.
* `reboot(BUTOS_RB_TEST_EXIT, n)` syncs and writes `n & 0x7f` to port 0xf4 (QEMU
  exit code `2n+1`); POWEROFF tries the ACPI ports of QEMU (0x604, 0xB004, 0x4004).
* Temporary `/sbin/init` (`userland/init/`, raw system calls, no libc) until the
  libc-based one: opens `/dev/console` as 0/1/2, runs `/bin/sh /etc/rc` (if both
  exist) or `/test/run`, then respawns `/bin/login` (`/bin/sh` without it) or just reaps orphans.
* Tests: raw-syscall programs in `tests/kernel/` and `tests/fs/` (shared runtime in `tests/rt/`,
  helpers in `tests/kernel/bin/`), ELF runner `tests/runner/` installed as
  `/test/run`; `tests/makefile` builds every `tests/*/makefile` (target `install`,
  with `ROOT`) into `build/tests/`.
