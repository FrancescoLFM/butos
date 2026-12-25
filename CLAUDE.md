# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

Butos is a 32-bit x86 kernel (GNU as + freestanding C99) booted from a raw disk image in QEMU, being turned into a small POSIX system (ring 3 processes, preemptive scheduler, signals, own libc, TinyCC). Makefile messages and `TODO.md` are in Italian; new code comments are in English.

## Build / run

Builds on Linux and macOS. `toolchain.mk` (included by every makefile) picks the compiler: native `gcc -m32` on Linux, `i686-elf-` cross toolchain on macOS (`brew install i686-elf-gcc dosfstools mtools qemu gdb`); override with `make CROSS=<prefix>`. Use `$(CC)/$(AS)/$(LD)/$(OBJCOPY)/$(STRIP)` and `$(MAKE)` in makefiles, never bare tool names, and stick to POSIX shell in recipes (no `echo -e`, GNU `stat`, `sed -i` without suffix). The FAT32 partition is populated with mtools (`mcopy`), no mounting/sudo.

- `make` — full build: boot stage 2 → kernel → real-mode bootloader/MBR → disk image `qemu/vhdd.img` → FAT32 partition (`mkfs.fat -s 1`, 512-byte clusters) filled with `build/sysroot/` via `mcopy -s` (every component installs there; today only `userland/init` → `/sbin/init`, plus `rootfs/` if present). `programs/` is no longer built (its programs are being ported to the libc in `userland/`).
- `make test` — builds `tests/` (every `tests/*/makefile`, target `install`, into `build/tests/`) and runs `scripts/run_tests.sh`: copies the image to `qemu/test.img`, puts `build/tests/*` in `/test` and `tests/rc.test` in `/etc/rc`, boots headless twice (`BOOTS`, `TIMEOUT` env vars) and expects `ALL TESTS PASSED` on the serial log each time, then runs `fsck.fat -n` on the partition. Logs: `build/test.boot<N>.log`, `build/test.log`.
- `make run` / `make vnc` — boot the image in `qemu-system-x86_64` (PIIX3 IDE disk, 2G RAM, COM1 on stdio: kernel output is mirrored there and serial input works as keyboard input).
- `make debug` — QEMU with `-s -S` plus gdb using `src/butos` symbols and `scripts/butos.gdb` (breaks at `kmain`). Build with `make -C src OPT=-O0` for usable debugging.
- `make disass` — objdump of the kernel ELF.
- `make compdb` — regenerate `compile_commands.json` (also done by `make`) via `scripts/compile_commands.py` (kernel, stage 2, every `userland/*` and `tests/*` makefile; per-file because flags and include roots differ).
- `make clean`.
- Sub-builds: `make -C src`, `make -C src/boot`, `make -C init`, `make -C userland/init`, `make -C tests ROOT=$PWD`.

Kernel C is compiled with `-Wall -Wextra -Werror -m32 -ffreestanding -nostdlib -mgeneral-regs-only -std=c99 -O2 -fno-omit-frame-pointer` (`OPT` overrides `-O2`); warnings break the build. `-mgeneral-regs-only` means no floating point/SSE in kernel code (user processes get FPU/SSE with per-process FXSAVE state). Includes are rooted at `src/` (`#include <libs/print.h>`, `<arch/idt.h>`, ...) plus `include/uapi` (`<butos/errno.h>`, ...: the ABI shared with the libc, frozen: add, never renumber). Kernel objects have `-MMD` header dependencies.

`doc/design.md` is the design contract of the POSIX overhaul; its last section lists what the kernel implements today and where it deviates.

## Boot chain and disk layout

Pieces are stitched together with `dd` in the top-level `makefile`. Sector offsets are not hard-coded: `layout.mk` computes them from the sizes of the built binaries (`STAGE2_LBA`, `KERNEL_LBA`, `FAT_LBA`, ...) and passes them to `init`/`mbr` with `--defsym`, so `src` and `src/boot` must be built before `init`:

1. `init/mbr/mbr.s` (sector 0, linked at 0x0600) — self-relocates, loads sector 1 to 0x7C00. Its partition table points at `FAT_LBA`.
2. `init/init.s` + `init/libs/*.s` (sector 1, 0x7C00) — real mode: reads stage 2 (to `bootloader_start` 0x7E00) and the kernel (to `kernel_start` 0xF000) with INT 13h extensions (`read_sector` splits reads into chunks so they never cross a 64K segment), loads GDT, enters protected mode, copies the kernel to 0x100000, jumps to stage 2. Addresses live in `init/include/macro.s`; the load windows bound stage 2 to 57 sectors and the kernel to 1158 (`*_MAX_SECTORS` in `layout.mk`, checked by `init/makefile`).
3. `src/boot/startk.c` (`STAGE2_LBA` = 2, linked at 0x7E00, self-contained) — identity maps and direct maps (0xC0000000) the first 16 MiB with 4 MiB PSE pages, enables paging, jumps to 0xC0100000.
4. Kernel `src/` (`KERNEL_LBA`, right after stage 2; physical 0x100000, linked at virtual 0xC0100000 via `src/butos.ld`). Entry `_start` in `src/entry.s` (section `.text.entry`, placed first): clears `.bss`, sets the boot stack, calls `kmain` in `main.c`.
5. FAT32 partition image written at `FAT_LBA` (right after the kernel) of `qemu/vhdd.img`; the root filesystem. The kernel finds it through the MBR partition table.

The FAT32 step runs as a separate `make fat` sub-make because recipes are expanded before running and the layout depends on binaries built earlier in `all`.

## Kernel architecture (`src/`)

Single CPU, ring 3 processes with a preemptive round-robin scheduler (PIT 100 Hz, 5-tick slices); the kernel itself is not preemptible (a process switches when it blocks or on return to user mode).

- `main.c` (`kmain`): GDT/TSS → IDT/PIC → serial, console, VGA → RAM size from CMOS → `vmm_init` (direct map of RAM, up to 768 MiB, with 4 MiB global pages) → `pmm_init` (frame bitmap) → `kheap_init` → FPU → `proc_init` (boot context = idle, pid 0) → PIT, RTC time → keyboard and COM1 input IRQs → `vfs_mount_root` → `proc_start_init("/sbin/init")` (pid 1, panics if missing) → `sched_idle`.
- `arch/`: `gdt.c` (selectors 0x08/0x10/0x1B/0x23, TSS 0x28 with `esp0` = current kernel stack), `idt.c` + `isr.s` (one `isr_common` → `trap_dispatch(struct trapframe *)`; exceptions from user mode become signals, page faults first try demand paging, kernel faults on user addresses inside `copy_*_user` return -EFAULT through `uaccess_fixup`, anything else panics), `pic.c`, `pit.c` (ticks, realtime/monotonic clocks), `fpu.c` (FXSAVE per process), `context.s` (`switch_context`, `fork_trampoline`), `uaccess.c` + `usercopy.s` (`copy_from_user/copy_to_user/strncpy_from_user`), `panic.c` (registers + frame-pointer backtrace, exits QEMU through isa-debug-exit), `cpu.h` (CR/EFLAGS helpers, `irq_save/irq_restore`).
- `mm/`: `pmm.c` (4 KiB frames), `kheap.c` (`kalloc/kcalloc/krealloc/kfree/aligned_kalloc`, coalescing free list over `pmm_alloc_contig` arenas), `vmm.c` (`struct mm`: page directory + VMA list; kernel PDEs shared; `mm_clone` for fork (eager copy), lazy heap/mmap/stack pages, `mm_brk/mm_mmap/mm_munmap/mm_mprotect`, 8 MiB stack below 0xC0000000, mmap area below 0xB0000000). `phys_to_virt/virt_to_phys` are `± 0xC0000000`.
- `proc/`: `proc.c` (`struct process`, pid allocation, `proc_fork`, `proc_exit` (reparent to init, zombies, SIGCHLD), `proc_wait`, process groups/sessions), `sched.c` (run queue, `schedule`, `sleep_on(wq, timeout)` → 0/-EINTR/-ETIMEDOUT, `wake_up`, `sched_tick`: CPU time, timeouts, `alarm`), `signal.c` (POSIX signals: default actions incl. stop/continue, handler frames on the user stack, `sigreturn`, `-ERESTARTSYS` restart with SA_RESTART), `exec.c` (static ET_EXEC ELF, `#!` scripts, System V stack with argv/envp/auxv, O_CLOEXEC, signal reset).
- `fs/`: `file.c` (`struct file` + `struct file_ops`, per-process `struct fdtable` of `OPEN_MAX` 64 with close-on-exec), `vfs.c` (interim: dispatch on path prefix — `/dev` devfs, `/proc` procfs, else FAT32), `fat32/vfat.c` (file_ops on top of the FAT32 code in `fat32/{fs,table,cache,dir,file}.c`; 8.3 names only), `devfs.c` (`console`, `tty`, `null`, `zero`), `procfs.c` (`self`, `meminfo`, `uptime`, `<pid>/{status,cmdline}`), `pipe.c` (64 KiB blocking ring), `path.c` (`path_resolve` for `.`/`..` against the cwd), `disk.c` (ATA disk + MBR partition offset).
- `drivers/`: VGA text mode, `console.c` (the tty: termios line discipline, echo, ISIG signals to the foreground process group, blocking reads woken by the keyboard/COM1 IRQs; output to VGA and COM1; ioctls TCGETS/TCSETS*, TIOCGWINSZ (80x25), TIOC[GS]PGRP, FIONREAD, KD[GS]ETKEYMAP), PS/2 keyboard (layouts in `scripts/keyboard/<name>.json`, `it` and `us`, turned into `src/drivers/keymaps.h` by `python3 keyboard_gen.py *.json > ../../src/drivers/keymaps.h`; boot layout from `make KEYMAP=us` (needs `make -C src clean`), switched at runtime by `ioctl(KDSETKEYMAP, "us")`. QEMU sends physical scancodes, so the host layout doesn't matter), `serial.c` (COM1), `rtc.c` (CMOS clock and memory size), PCI enumeration, ATA PIO.
- `sys/`: `syscall.c` (table indexed by `<butos/syscall.h>` numbers; `syscall_dispatch` maps -ERESTARTSYS to restart/EINTR) + handlers in `sys_proc.c`, `sys_signal.c`, `sys_time.c`, `sys_mm.c`, `sys_fs.c`, `sys_misc.c`. Kernel functions return `-errno` (`<butos/errno.h>`); follow that style.
- `libs/`: kernel-only `string`, `print` (`printk`, `ksnprintf`: to the klog ring and the console), `klog`.

## System calls / user programs

- `int 0x80` (DPL 3): number in EAX, arguments in EBX ECX EDX ESI EDI EBP, result in EAX, `-errno` on failure; unknown numbers return -ENOSYS. Numbers and structures are in `include/uapi/butos/` (raw inline wrappers in `<butos/syscall_raw.h>`). Adding a syscall: number in `include/uapi/butos/syscall.h` (append only), handler `sys_<name>` declared in `src/sys/syscall.h`, implemented in the matching `sys_*.c`, `SC(...)` entry in `src/sys/syscall.c`.
- User pointers are only touched through `copy_from_user/copy_to_user/strncpy_from_user` (or `user_range_ok`); file_ops receive kernel buffers (the syscall layer bounces through `kalloc`).
- Programs are static i386 ELF executables linked at 0x08048000, started with the System V stack (argc, argv, envp, auxv). The libc lives in `userland/libc/` (separate work). `userland/init/` is a temporary `/sbin/init` with its own crt0 and raw syscalls: opens `/dev/console` as fd 0/1/2, runs `/bin/sh /etc/rc` if both exist (else `/test/run`), then respawns `/bin/sh` (or just reaps orphans when there is no shell).
- Tests: `tests/kernel/*.c` are raw-syscall test programs (one per file, 8.3 names, no libc) linked with the tiny runtime in `tests/rt/` (`crt0.s`, `rt.c`: `CHECK`/`CHECK_EQ`, `fail`, `spawn`, `wait_for`, `sig_handle`, ...); helpers they exec go in `tests/kernel/bin/`. `tests/runner/run.c` is `/test/run`: runs every regular file of every `/test/<suite>/` (sorted, cwd = the suite dir, 30 s timeout) and prints `PASS <suite>/<name>` / `FAIL ...`. A test passes when it exits 0. Tests must be idempotent (the harness boots twice); `/tmp` is on the FAT32 partition.

## Docs

`README.md` describes the directory layout; `doc/` is intended to mirror the source tree with per-file docs but is mostly empty. `TODO.md` lists the roadmap (ELF support, timers, processes, scheduling, libc).
