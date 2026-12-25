/*
 * TinyCC configuration for the native butos compiler (/usr/bin/tcc).
 * Used instead of the config.h written by tcc's configure script; the
 * makefile compiles the vendored tcc.c (ONE_SOURCE) with -I to this
 * directory. The host cross compiler gets a generated copy with paths into
 * the build tree (see ports/tinycc/makefile).
 */
#define TCC_VERSION "0.9.28rc"

/* i386 ELF, OS butos (patches/0001): __butos__ __unix__ __i386__ __ELF__.
   Internally tcc still uses its Linux/ELF code paths (TARGETOS_Linux). */
#define TCC_TARGET_I386 1
#define TARGETOS_butos 1

/* No dynamic loader on butos: tcc links static ET_EXEC programs (entry
   _start, base 0x08048000) and does not need <dlfcn.h>. */
#define CONFIG_TCC_STATIC 1
#define CONFIG_TCC_SWITCHES "-static"

/* tcc -run resolves libc symbols in tcc's own libc (patches/0002) */
#define CONFIG_TCC_RTSYMS 1

/* tccdefs.h compiled in; no bounds checker, backtraces or threads */
#define CONFIG_TCC_PREDEFS 1
#define CONFIG_TCC_BCHECK 0
#define CONFIG_TCC_BACKTRACE 0
#define CONFIG_TCC_SEMLOCK 0

/* Paths ({B} = CONFIG_TCCDIR, or -B) */
#define CONFIG_TCCDIR "/usr/lib/tcc"
#define CONFIG_TCC_SYSINCLUDEPATHS "{B}/include:/usr/include"
#define CONFIG_TCC_LIBPATHS "{B}:/usr/lib"
#define CONFIG_TCC_CRTPREFIX "/usr/lib"
