# Butos target design (POSIX overhaul)

This is the contract every part of the overhaul builds against. The ABI
headers in `include/uapi/butos/` are the single source of truth for numbers
and structures; this file explains how they are used.

## Repository layout

```
init/                 MBR + real-mode loader (unchanged in principle)
src/                  kernel, includes rooted at src/ plus include/uapi (<butos/...>)
  arch/               gdt.c (with TSS), idt.c, isr.s, pic.c, pit.c, fpu.c, context.s
  mm/                 pmm.c, vmm.c, kheap.c
  proc/               proc.c, sched.c, signal.c, exec.c, wait.c
  fs/                 vfs.c, namei.c, file.c, pipe.c, fat32/, procfs.c, devfs.c, tmpfs.c
  drivers/            vga, console (ANSI), tty (termios), keyboard, serial, rtc, ata, pci
  sys/                syscall.c (dispatch table) + sys_proc.c, sys_fs.c, sys_mm.c, ...
  libs/               kernel-only string, print (printk -> klog ring + serial), queue
include/uapi/butos/   ABI headers shared by kernel and libc (installed to /usr/include/butos)
userland/
  libc/               include/, src/, crt/ -> libc.a, libm.a, crt1.o, crti.o, crtn.o
  mk/                 prog.mk (generic program rules), user.ld (single linker script)
  <group>/<prog>/     programs (one dir each, a 2-line makefile including prog.mk)
rootfs/               static files copied as-is to the partition (etc/rc, etc/profile...)
ports/tinycc/         vendored TinyCC + butos patches
tests/                rc.test, run.sh, kernel/, libc/, fs/, sh/, prog/, tcc/
build/sysroot/        staging tree copied onto the FAT32 partition by `make fat`
```

Build products are installed into `build/sysroot/<path>` (e.g. `build/sysroot/bin/ls`);
the top-level makefile copies the whole sysroot to the partition with `mcopy -s`.
Tests are built into `build/tests/` and copied to `/test` only on the test image.

## Physical memory

* Size from CMOS (0x30/0x31: KiB above 1 MiB up to 64 MiB, 0x34/0x35: 64 KiB blocks
  above 16 MiB). QEMU sets both. Usable RAM is capped at 768 MiB (direct map size).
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
| 0xF0000000-0xFFFFFFFF     | reserved                                                |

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
* `fork` copies the address space (eager copy or copy-on-write), shares open files.
* `execve` loads static ET_EXEC i386 ELF files, closes O_CLOEXEC descriptors, resets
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

* Per-process table of `OPEN_MAX` (64) slots: `struct file *` + close-on-exec flag.
* `struct file` (open file description, shared by dup/fork): refcount, flags (O_*),
  offset, `struct vnode *` (or a pipe/tty/device), `const struct file_ops *`
  (read, write, lseek, ioctl, poll, getdents, stat, close).
* VFS: mount table (`/` FAT32, `/proc` procfs, `/dev` devfs, `/tmp` tmpfs), path
  lookup with `.`, `..` and mount points, vnode cache keyed by (fs, inode number).
* FAT32 supports long file names (read and write), rename, truncate, timestamps.
  Mode is synthesized: directories 0755, files 0755 (0555 if read-only attribute).
  All files belong to uid 0 / gid 0.
* Standard streams: init opens `/dev/console` as fd 0, 1, 2; children inherit them.

## Terminal

* `/dev/console` (VGA + PS/2 keyboard, mirrored to COM1, input also from COM1) and
  `/dev/ttyS0` are ttys with termios (Linux values in `<butos/termios.h>`): canonical
  mode with editing, ECHO, ISIG (Ctrl+C SIGINT, Ctrl+\ SIGQUIT, Ctrl+Z SIGTSTP to
  the foreground process group), Ctrl+D EOF, raw mode with VMIN/VTIME.
* VGA output interprets ANSI/VT100: CSI cursor movement (A B C D H f), erase (J K),
  SGR colors (30-37, 40-47, 90-97, 1, 0), save/restore cursor. 80x25.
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
