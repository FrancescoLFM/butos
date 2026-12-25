# Compiler and linker settings for programs linked against the butos libc.
# Included by prog.mk and by multi-program makefiles (tests/libc).
# Defines BUTOS_CFLAGS, BUTOS_LDFLAGS, BUTOS_CRT_BEGIN/END, BUTOS_LIBS and
# the BUTOS_LINK command: $(call BUTOS_LINK,<objects>,<output>).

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

.DEFAULT_GOAL := all

$(LIBC_B)/libc.a:
	$(MAKE) -C $(LIBC)
