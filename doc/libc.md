# The butos libc

`userland/libc/` is the C library of butos user programs: the shared
`libc.so.1`, which is also the dynamic linker (`doc/dynlink.md`), and a static `libc.a`
(C99 + a large POSIX subset), `libm.a` (kept for `-lm`, the math functions
live in `libc.a`), and the startup objects `crt1.o`, `crti.o`, `crtn.o`. It
talks to the kernel only through the ABI headers in `include/uapi/butos/`
(`int $0x80`, see `doc/design.md`).

## Layout

```
userland/libc/
  include/          public headers (installed to /usr/include)
  crt/              crt1.s (_start), crti.s/crtn.s (_init/_fini frames)
  src/internal/     libc.h (private helpers), syscall.h (__sysret: -errno -> errno)
  src/start/        __libc_start: argc/argv/envp/auxv, init/fini arrays, errno, environ
  src/ldso/         dynamic linker, <dlfcn.h>
  src/sys/          system call wrappers: file.c fs.c proc.c mm.c time.c poll.c
  src/stdio/        FILE streams, printf/scanf engines, popen, fmemopen, open_memstream
  src/stdlib/       strtod/strtol, qsort, rand, exit/atexit/abort, system, mkstemp, realpath
  src/fp/           exact decimal <-> binary conversion (bignum), shared by strtod and printf
  src/malloc/       allocator: brk heap + mmap regions, binned free lists
  src/string/ ctype/ env/ exec/ signal/ time/ dirent/ regex/ pwd/ locale/ wchar/ math/ misc/
  src/net/          inet.c (addresses), if.c, resolv.c (/etc/hosts and DNS), netdb.c (getaddrinfo, ...)
  hosttest/         host test harness (make hosttest) and the shared test cases
userland/mk/
  user.ld           linker script of static programs (0x08048000, text and data segments)
  libc.mk           compiler/linker flags for programs using the libc
  prog.mk           generic rules for a one-program directory
scripts/butos-gcc   cross compiler wrapper (sh)
tests/libc/         target tests (run on butos by make test)
```

## Building

```
make -C userland/libc                 # build/: libc.a libm.a crt1.o crti.o crtn.o
make -C userland/libc install DESTDIR=<root>/build/sysroot
make -C userland/libc hosttest        # pure parts on the host, host libc as oracle
make -C userland/libc clean
```

`install` copies `include/` and `include/uapi/butos/*.h` (as `<butos/...>`) to
`$(DESTDIR)/usr/include` and the libraries and crt objects (debug info stripped)
to `$(DESTDIR)/usr/lib`. The compiler's own headers (`stdarg.h`, `stddef.h`,
`stdbool.h`, `float.h`, `stdalign.h`, `stdnoreturn.h`, `iso646.h`, `varargs.h`)
are not part of the libc: gcc and tcc provide them.

The library is compiled with `-ffreestanding -fno-builtin -nostdinc
-ffunction-sections -fdata-sections`; the 64-bit arithmetic helpers of libgcc
(`__udivdi3`, `__moddi3`, ...) are copied into `libc.a`, so a program linked
by a compiler without libgcc (tcc) still finds them.

## Building a program

With the generic makefile, a program directory needs only:

```make
PROG = ls
include ../../mk/prog.mk
```

Variables: `PROG`, `SRCS` (default `*.c`), `INSTALL_DIR` (default `/usr/bin`),
`LDLIBS`, `EXTRA_CFLAGS`, `STRIP_ON_INSTALL=0`. Targets: `all`,
`install` (into `$(DESTDIR)$(INSTALL_DIR)`), `clean`. See `userland/example/`.
Makefiles building several programs include `userland/mk/libc.mk` and link with
`$(call BUTOS_LINK,<objects>,<output>)` (see `tests/libc/makefile`).

One-off builds use the wrapper, which takes the usual gcc options:

```
scripts/butos-gcc -O2 -o hello hello.c
scripts/butos-gcc -c foo.c
```

Programs of `userland/` use the shared library, unless their makefile has `STATIC = 1`;
those of `BUTOS_LINK` and of the wrapper are static. All are linked at 0x08048000, entry
`_start`; the static ones with two PT_LOAD segments (R-X text/rodata, RW- data/bss on its own page).
`-lm` works but is not needed.

## TinyCC on butos

The native compiler uses the installed tree directly:

* headers from `/usr/include` (libc + `butos/`) and tcc's own include dir;
* `crt1.o`, `crti.o`, `crtn.o` and `libc.a` from `/usr/lib` (static link,
  `libtcc1.a` after `libc.a`);
* headers parse with tcc: GCC-only constructs are guarded by
  `#if defined(__GNUC__) && !defined(__TINYC__)` (attributes, `__builtin_*`);
  `<math.h>` classification macros fall back to functions (`__fpclassify`,
  `__signbit`) under tcc;
* `__libc_start` runs `.preinit_array`, `_init`, `.init_array` (and the
  matching fini functions at exit) using the `__init_array_start`-style
  symbols, which both `user.ld` and the tcc linker define; they are weak, so a
  link without them works too.

## Implemented

* Start-up: `_start` (SysV i386 stack: argc, argv, envp, auxv) ->
  `__libc_start` (environ, `__progname`, `AT_PAGESZ`, constructors) ->
  `exit(main(...))`. `errno` is one for each thread (`__errno_location`).
* System calls: every syscall in `<butos/syscall.h>` has a POSIX wrapper
  (`read/write/open/openat/close/lseek/dup/dup2/dup3/pipe/pipe2/fcntl/ioctl/
  readv/writev/pread/pwrite/poll/select/stat/fstat/lstat/fstatat/access/
  chdir/getcwd/mkdir/rmdir/unlink/rename/link/symlink/readlink/truncate/
  chmod/chown/utime/utimes/statvfs/mount/umount/fork/vfork/execve/wait/
  waitpid/wait3/wait4/waitid/kill/getpid.../setsid/setpgid/uid-gid calls/
  brk/sbrk/mmap/munmap/mprotect/msync/nanosleep/clock_*/gettimeofday/times/alarm/
  setitimer/sigaction/sigprocmask/sigsuspend/sigpending/pause/uname/
  sethostname/reboot/getrusage/sched_yield`, plus `syscall()`.
* Threads (`src/thread/`): `pthread_*` (creation, join, detach, mutexes of the three types,
  condition variables, read-write locks, barriers, spin locks, once, keys, `atfork`),
  `<semaphore.h>`, `__thread`. The control block of a thread (`internal/pthread_impl.h`)
  is where `%gs:0` points, right after its thread local storage; everything that waits does
  it on a futex. malloc, stdio (a lock for each `FILE`) and `atexit` only lock once a second
  thread exists. The libc itself has no `__thread` variables: the linker of tcc has no TLS.
* Shared memory: `mmap(MAP_SHARED)` of files and anonymous, `shm_open` (files of `/run/shm`),
  System V segments (`shmget`..., files of `/tmp`; `IPC_RMID` as in POSIX: who has it attached keeps
  it, nobody else can attach it). No System V semaphores or message queues.
* `inotify_*` (`<sys/inotify.h>`), `getrandom`, `getentropy`; `arc4random` and the names of `mkstemp`
  come from the kernel too, never from a seed.
* `openat`, `fstatat`, `unlinkat`, `renameat`, `linkat`, `symlinkat`, `readlinkat`, `mkdirat`, `faccessat`,
  `fchmodat`, `fchownat`, `utimensat`, `futimens` (`src/sys/at.c`): the kernel has no such calls, they go through
  the links of `/proc/self/fd`, so `/proc` must be mounted if the descriptor isn't `AT_FDCWD`.
* `<stdio_ext.h>`: `__fpending`, `__fseterr` and what gnulib wants to know of a `FILE`.
* stdio: buffered `FILE` (full/line/unbuffered, line buffering decided by
  `isatty`), `fopen/fdopen/freopen/fclose/fflush/fread/fwrite/fgets/getline/
  getdelim/ungetc/fseek(o)/ftell(o)/fgetpos/setvbuf/tmpfile/tmpnam/popen/
  pclose/fmemopen/open_memstream/perror/remove/rename`, and `printf`/`scanf`
  families (`%n$` positional arguments, `* `, all length modifiers, `%a`,
  `%m`, `%ms`); `printf` of `float/double/long double` is exact and correctly
  rounded (bignum, `%f` of `1e300` prints every digit).
* stdlib: `strtod/strtof/strtold` correctly rounded (hex floats, inf/nan,
  ERANGE), `strtol` family, `qsort` (introsort), `bsearch`, `rand/random/
  drand48`, `getenv/setenv/unsetenv/putenv/clearenv`, `atexit/exit/_Exit/
  abort/quick_exit`, `system`, `mkstemp/mkdtemp/mktemp`, `realpath`,
  `getsubopt`, `ecvt/fcvt/gcvt`, `malloc/calloc/realloc/free/
  posix_memalign/aligned_alloc/memalign/valloc/reallocarray`.
* malloc: boundary tags with 96 size bins, a top chunk grown with `brk`
  (mmap'd regions when `brk` fails), blocks of 256 KiB or more get their own
  mapping and are returned with `munmap`; 16-byte alignment; corruption
  checks abort.
* string.h/strings.h (all C99 + POSIX + BSD `strl*`, `strsep`, `memmem`...),
  ctype.h (C locale), wchar.h/wctype.h (UTF-8, wide strings, `wcwidth`).
* exec family (`execl/execle/execlp/execv/execvp/execvpe/fexecve`; scripts
  without `#!` run through `/bin/sh`), `posix_spawn(p)` with file actions and
  attributes (exec errors reported through a close-on-exec pipe).
* Signals: `sigaction` installs the libc restorer (`SA_RESTORER`, calls
  `SYS_sigreturn`), `signal`, sigset ops, `raise`, `killpg`, `psignal`,
  `strsignal`; `setjmp/longjmp/sigsetjmp/siglongjmp` in assembly.
* time: `time/gmtime/localtime/mktime/timegm/strftime/strptime/asctime/
  ctime/difftime`, all reentrant `_r` versions.
* termios via ioctl (`tcgetattr/tcsetattr/cfmakeraw/cf*speed/tcflush/
  tcgetpgrp/tcsetpgrp`), `isatty`, `ttyname`, `getpass`.
* dirent (`opendir/fdopendir/readdir/readdir_r/rewinddir/seekdir/telldir/
  scandir/alphasort`), `ftw/nftw`, `glob`, `fnmatch`, `basename/dirname`.
* Network: `inet_*`, `if_nametoindex` and friends, `getaddrinfo`, `getnameinfo`,
  `gethostbyname/addr`, `getservby*`, `getprotoby*`; IPv4 only. Names come from
  `/etc/hosts` and the DNS servers of `/etc/resolv.conf`, without a cache.
* regex: BRE and ERE with classes, intervals, backreferences and GNU
  `\< \> \b \B \w \s \``; leftmost-longest matching by an NFA simulation
  (linear time), subexpressions by a backtracking pass on the found span.
* `getopt`, `getopt_long`, `getopt_long_only` (GNU permutation, `+`/`-`
  prefixes, `POSIXLY_CORRECT`).
* pwd.h/grp.h/shadow.h from `/etc/passwd`, `/etc/group` and `/etc/shadow` (built-in
  `root` entries when the first two are missing), `initgroups`, `lckpwdf`, `crypt`
  (SHA-256 and SHA-512), `getlogin`, `secure_getenv` (`AT_SECURE`), `err.h`, syslog (to stderr),
  `locale.h`/`langinfo.h` (any name is accepted, for the message catalogs of `gettext`; the
  behaviour is that of C.UTF-8, but for the names of days and months in Italian), `iconv` (UTF-8, UTF-16,
  UTF-32, ASCII, ISO-8859-1 and 15, CP1252), `sysconf/pathconf/confstr`.
* math.h: the whole C99 set for float/double/long double on the x87 FPU
  (`fsin`, `fyl2x`, `f2xm1`, `fpatan`, `fprem1`...), plus `fenv.h`.

## Limitations

* Threads: no `pthread_cancel`, one scheduling policy, no robust mutexes.
  The tables of `getpwnam`, `gethostbyname`, `strtok` and the like are one for the whole
  process, as POSIX allows: use the `_r` functions.
* Time zones: always UTC (`localtime == gmtime`, `TZ` ignored).
* Locale: only "C"/"POSIX" (multibyte functions always speak UTF-8).
* `SA_SIGINFO` handlers get a `struct butos_sigcontext *` as context, there is no
  `ucontext_t`; `sigaltstack` is `ENOSYS`.
* `*at()` functions accept only `AT_FDCWD` or absolute paths (`ENOSYS`
  otherwise); `futimens`, `mkfifo` are `ENOSYS`; `mknod` is `EPERM`.
* `fcntl` record locks always succeed (`F_GETLK` reports `F_UNLCK`), `flock`
  is a no-op; `setitimer` only supports `ITIMER_REAL`, in steps of 10 ms.
* `grantpt` has nothing to do: the kernel gives a terminal to whoever opened its master. `<pty.h>` has `openpty`,
  `forkpty` and `login_tty`.
* Patterns with backreferences use only the backtracking matcher, bounded by
  a step budget (exotic patterns may be cut short); POSIX rules for which
  subexpression gets which text are approximated by "first path in priority
  order that ends at the leftmost-longest end".
* `%a` prints denormals normalized (`0x1p-1074`), like macOS, not like glibc.
* Math functions are accurate to about 1 ulp, not correctly rounded; `fma`
  is not fused; Bessel and gamma functions use series/Lanczos (~1e-15).

## Tests

* `make -C userland/libc hosttest`: the portable sources (string, ctype, fp,
  strtod/strtol, qsort, env, stdio, printf/scanf, malloc, regex, fnmatch,
  getopt, libgen, time, wchar, locale) are compiled for the host with every
  libc symbol renamed (`printf` -> `b_printf`, `build/host/rename.h` is made
  from the symbols defined in `libc.a`) and linked with small stubs mapping
  the needed system calls to the host (`hosttest/hoststubs.c`). It runs the
  shared cases (`hosttest/cases.c`) and randomized comparisons with the host
  libc: printf of random doubles in 28 formats, strtod/strtof of random
  decimal and hex strings, strtol, strftime and regex (ERE whole-match
  positions).
* `tests/libc/` (run on butos by `make test`, suite `libc`): `pure` (the same
  shared cases on the target), `stdio`, `malloc` (32 MiB stress), `proc`
  (fork/exec/wait/posix_spawn), `signal`, `setjmp`, `env`, `time`, `dirent`,
  `popen` (skipped without `/bin/sh`), `termios` (skipped without a
  terminal), `math`. Helpers in `bin/`, data files in `data/`.
