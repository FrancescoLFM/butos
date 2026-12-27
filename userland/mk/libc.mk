# Compiler and linker settings for programs linked against the butos libc.
# Included by prog.mk and by multi-program makefiles (tests/libc).
# Defines BUTOS_CFLAGS, BUTOS_LDFLAGS, BUTOS_CRT_BEGIN/END, BUTOS_LIBS and
# the BUTOS_LINK command: $(call BUTOS_LINK,<objects>,<output>), which makes a
# static program; BUTOS_LINK_DYN makes one that uses /lib/libc.so.1, and
# BUTOS_LINK_SO,<objects>,<output>,<soname> a shared library (objects compiled
# with BUTOS_PIC after BUTOS_CFLAGS).

BUTOS_MK_DIR := $(dir $(lastword $(MAKEFILE_LIST)))
ifndef ROOT
ROOT := $(abspath $(BUTOS_MK_DIR)/../..)
endif

include $(ROOT)/toolchain.mk

LIBC     := $(ROOT)/userland/libc
LIBC_B   := $(LIBC)/build
UAPI     := $(ROOT)/include/uapi
GCCINC   := $(shell $(CC) -m32 -print-file-name=include)
LIBGCC   := $(shell $(CC) -m32 -print-libgcc-file-name)
LDSCRIPT := $(ROOT)/userland/mk/user.ld

BUTOS_CFLAGS  := -m32 -march=i686 -nostdinc -isystem $(LIBC)/include -isystem $(UAPI) -isystem $(GCCINC) \
                 -fno-pie -fno-stack-protector -fno-asynchronous-unwind-tables \
                 -ffunction-sections -fdata-sections
BUTOS_LDFLAGS := -m32 -nostdlib -static -no-pie -Wl,--gc-sections -Wl,--build-id=none \
                 -Wl,-z,noexecstack -T $(LDSCRIPT)
BUTOS_CRT_BEGIN := $(LIBC_B)/crt1.o $(LIBC_B)/crti.o
BUTOS_CRT_END   := $(LIBC_B)/crtn.o
BUTOS_LIBS      := $(LIBC_B)/libc.a $(LIBC_B)/libm.a $(LIBGCC) $(LIBC_B)/libc.a

BUTOS_LINK = $(CC) $(BUTOS_LDFLAGS) $(BUTOS_CRT_BEGIN) $(1) $(LDLIBS) $(BUTOS_LIBS) $(BUTOS_CRT_END) -o $(2)

BUTOS_PIC      := -fPIC
BUTOS_DYNFLAGS := -m32 -nostdlib -no-pie -Wl,--gc-sections -Wl,--build-id=none -Wl,-z,noexecstack \
                  -Wl,-z,now -Wl,-z,relro -Wl,--hash-style=gnu -Wl,-dynamic-linker,/lib/ld-butos.so.1
BUTOS_LINK_DYN = $(CC) $(BUTOS_DYNFLAGS) $(BUTOS_CRT_BEGIN) $(1) $(LDLIBS) $(LIBC_B)/libc.so.1 $(LIBGCC) \
                 $(BUTOS_CRT_END) -o $(2)
BUTOS_LINK_SO  = $(LD) -m elf_i386 -shared -soname $(3) --hash-style=gnu -z now -z relro -z noexecstack \
                 --build-id=none $(1) $(LDLIBS) $(LIBC_B)/libc.so.1 $(LIBGCC) -o $(2)

.DEFAULT_GOAL := all

$(LIBC_B)/libc.a $(LIBC_B)/libc.so.1:
	$(MAKE) -C $(LIBC)
