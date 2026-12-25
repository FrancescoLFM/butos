# TinyCC for butos (see doc/tcc.md).
#
# The vendored tree src/ is never modified: it is copied to build/src and
# the patches in patches/ are applied there. Products (in build/):
#
#   tcc             the native butos compiler (/usr/bin/tcc): tcc.c built as
#                   ONE_SOURCE with the cross gcc and linked with the butos
#                   libc, configured by config/config.h
#   host/i386-tcc   a host cross compiler with the same configuration but
#                   paths into this source tree (libc headers, libc build);
#                   builds libtcc1.a and can check that code compiles with tcc
#   host/lib/       its CONFIG_TCCDIR, installed as /usr/lib/tcc: tcc's
#                   headers (include/), libtcc1.a, runmain.o (for -run)
#   selfsrc/        the sources of tcc, config.h and rtsyms.c, for compiling
#                   tcc inside butos (tests/tcc)
#
# Targets: all, install (DESTDIR), selfsrc, check-libc (compile the libc
# with the host tcc), clean.

ROOT ?= $(abspath ../..)
include $(ROOT)/userland/mk/libc.mk

NM      = $(CROSS)nm
HOSTCC ?= cc

DESTDIR ?= $(ROOT)/build/sysroot
TOP      = $(ROOT)/ports/tinycc
B        = $(TOP)/build
SRC      = $(B)/src
HOST     = $(B)/host
TCCDIR   = $(HOST)/lib
HOSTTCC  = $(HOST)/i386-tcc

PATCHES  = $(sort $(wildcard $(TOP)/patches/*.patch))
VENDORED = $(wildcard $(TOP)/src/*.[ch] $(TOP)/src/include/*.h $(TOP)/src/lib/*.[cS])

# Vendored code: tcc's own warning set is not ours, so no -Wall/-Werror
TCC_CFLAGS = -O2 $(BUTOS_CFLAGS) -DONE_SOURCE=1 -I$(TOP)/config

# libtcc1.a members for i386 (tcc's lib/Makefile, native build without
# bounds checking and backtraces); runmain.o is loaded by -run
LIBTCC1_OBJS = libtcc1.o stdatomic.o atomic.o builtin.o alloca.o alloca-bt.o \
               pic86.o dsohandle.o tcov.o
LIBTCC1_OBJS := $(addprefix $(TCCDIR)/obj/,$(LIBTCC1_OBJS))

# Headers installed in /usr/lib/tcc/include
TCC_HEADERS = float.h stdalign.h stdarg.h stdatomic.h stdbool.h stddef.h \
              stdnoreturn.h tccdefs.h tgmath.h varargs.h

# tcc sources needed for a ONE_SOURCE i386 build (self-hosting test)
SELF_SRCS = tcc.c tcc.h libtcc.c libtcc.h tccpp.c tccgen.c tccdbg.c tccelf.c \
            tccasm.c tccrun.c tcctools.c tcctok.h i386-gen.c i386-link.c \
            i386-asm.c i386-asm.h i386-tok.h elf.h dwarf.h stab.h stab.def \
            tccdefs_.h

.PHONY: all
all: $(B)/tcc $(TCCDIR)/libtcc1.a $(TCCDIR)/runmain.o

# --- patched source tree -------------------------------------------------

$(SRC)/.stamp: $(VENDORED) $(PATCHES)
	rm -rf $(SRC)
	mkdir -p $(B)
	cp -R $(TOP)/src $(SRC)
	for p in $(PATCHES); do patch -s -p1 -d $(SRC) < $$p || exit 1; done
	touch $@

# tccdefs.h as C strings (CONFIG_TCC_PREDEFS)
$(SRC)/tccdefs_.h: $(SRC)/.stamp
	$(HOSTCC) -DC2STR $(SRC)/conftest.c -o $(B)/c2str
	$(B)/c2str $(SRC)/include/tccdefs.h $@

# --- native compiler -----------------------------------------------------

$(B)/tcc.o: $(SRC)/tccdefs_.h $(TOP)/config/config.h
	$(CC) $(TCC_CFLAGS) -c $(SRC)/tcc.c -o $@

# Table of the libc symbols for -run (patches/0002)
$(B)/rtsyms.c: $(LIBC_B)/libc.a $(TOP)/gensyms.sh
	sh $(TOP)/gensyms.sh $(NM) $(LIBC_B)/libc.a > $@

$(B)/rtsyms.o: $(B)/rtsyms.c
	$(CC) -O2 $(BUTOS_CFLAGS) -Wall -Wextra -Werror -c $< -o $@

$(B)/tcc: $(B)/tcc.o $(B)/rtsyms.o $(LDSCRIPT) $(LIBC_B)/libc.a
	$(call BUTOS_LINK,$(B)/tcc.o $(B)/rtsyms.o,$@)

# --- host cross compiler and runtime library -----------------------------

$(HOST)/config.h: $(TOP)/config/config.h $(TOP)/makefile
	mkdir -p $(HOST)
	sed -e '/CONFIG_TCCDIR/d' -e '/CONFIG_TCC_SYSINCLUDEPATHS/d' \
	    -e '/CONFIG_TCC_LIBPATHS/d' -e '/CONFIG_TCC_CRTPREFIX/d' \
	    -e '/CONFIG_TCC_RTSYMS/d' $(TOP)/config/config.h > $@.tmp
	printf '%s\n' \
	    '/* host cross compiler: paths into the build tree */' \
	    '#define CONFIG_TCCDIR "$(TCCDIR)"' \
	    '#define CONFIG_TCC_SYSINCLUDEPATHS "{B}/include:$(LIBC)/include:$(UAPI)"' \
	    '#define CONFIG_TCC_LIBPATHS "{B}:$(LIBC_B)"' \
	    '#define CONFIG_TCC_CRTPREFIX "$(LIBC_B)"' >> $@.tmp
	mv $@.tmp $@

$(HOSTTCC): $(SRC)/tccdefs_.h $(HOST)/config.h
	$(HOSTCC) -O2 -w -DONE_SOURCE=1 -I$(HOST) $(SRC)/tcc.c -o $@ -lm

$(TCCDIR)/include/.stamp: $(SRC)/.stamp
	mkdir -p $(TCCDIR)/include
	cd $(SRC)/include && cp $(TCC_HEADERS) $(TCCDIR)/include/
	touch $@

$(TCCDIR)/obj/%.o: $(SRC)/lib/%.c $(HOSTTCC) $(TCCDIR)/include/.stamp
	mkdir -p $(TCCDIR)/obj
	$(HOSTTCC) -c $< -o $@

$(TCCDIR)/obj/%.o: $(SRC)/lib/%.S $(HOSTTCC) $(TCCDIR)/include/.stamp
	mkdir -p $(TCCDIR)/obj
	$(HOSTTCC) -c $< -o $@

# libc.a carries copies of libgcc's 64-bit helpers (__divdi3...), which
# libtcc1.o defines too: they are made weak here, otherwise a program
# needing both libtcc1.o and one of those libc members fails to link
# ("defined twice").
$(TCCDIR)/libtcc1.a: $(LIBTCC1_OBJS) $(LIBC_B)/libc.a
	rm -f $@ $(TCCDIR)/obj/weak.lst
	for o in $(LIBTCC1_OBJS); do $(NM) -g --defined-only $$o; done | \
	    awk 'NF == 3 { print $$3 }' | sort -u > $(TCCDIR)/obj/tcc1.sym
	$(NM) -g --defined-only $(LIBC_B)/libc.a | awk 'NF == 3 { print $$3 }' | \
	    sort -u | comm -12 - $(TCCDIR)/obj/tcc1.sym > $(TCCDIR)/obj/weak.lst
	for o in $(LIBTCC1_OBJS); do \
	    $(OBJCOPY) --weaken-symbols=$(TCCDIR)/obj/weak.lst $$o $$o.w || exit 1; done
	$(HOSTTCC) -ar rcs $@ $(LIBTCC1_OBJS:=.w)

$(TCCDIR)/runmain.o: $(TCCDIR)/obj/runmain.o
	cp $< $@

# --- tcc sources for self-hosting tests -----------------------------------

.PHONY: selfsrc
selfsrc: $(B)/selfsrc/.stamp

$(B)/selfsrc/.stamp: $(SRC)/tccdefs_.h $(B)/rtsyms.c $(TOP)/config/config.h
	rm -rf $(B)/selfsrc
	mkdir -p $(B)/selfsrc
	cd $(SRC) && cp $(SELF_SRCS) $(B)/selfsrc/
	cp $(TOP)/config/config.h $(B)/rtsyms.c $(B)/selfsrc/
	touch $@

# --- libc check ---------------------------------------------------------

# Compiles every libc source with the host i386-tcc (objects discarded).
# src/math/math.c is skipped: its x87 inline asm uses the "t"/"u"
# constraints, which tcc does not implement.
LIBC_TCC_SKIP = $(LIBC)/src/math/math.c
LIBC_TCC_SRCS = $(filter-out $(LIBC_TCC_SKIP),$(wildcard $(LIBC)/src/*/*.c))

.PHONY: check-libc
check-libc: $(HOSTTCC) $(TCCDIR)/include/.stamp
	mkdir -p $(B)/libc-check
	for c in $(LIBC_TCC_SRCS); do \
	    $(HOSTTCC) -fno-builtin -I$(LIBC)/src -c $$c -o $(B)/libc-check/obj.o || exit 1; \
	done
	rm -rf $(B)/libc-check
	@echo "libc: $(words $(LIBC_TCC_SRCS)) sources compiled with tcc"

# --- install ---------------------------------------------------------------

.PHONY: install
install: all
	mkdir -p $(DESTDIR)/usr/bin $(DESTDIR)/usr/lib/tcc/include
	cp $(B)/tcc $(DESTDIR)/usr/bin/tcc
	$(STRIP) $(DESTDIR)/usr/bin/tcc
	cp $(TCCDIR)/libtcc1.a $(TCCDIR)/runmain.o $(DESTDIR)/usr/lib/tcc/
	cp $(TCCDIR)/include/*.h $(DESTDIR)/usr/lib/tcc/include/

.PHONY: clean
clean:
	rm -rf $(B)
