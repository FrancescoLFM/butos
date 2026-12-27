# Butos libc: libc.a, libm.a, libpthread.a, libdl.a and the crt objects in build/, and
# libc.so.1, the shared library that is also the dynamic linker (doc/dynlink.md).
#   make            compila la libreria
#   make install    installa header e librerie in $(DESTDIR)/usr/{include,lib}
#   make hosttest   compila le parti pure per l'host (macOS/Linux) e le testa
#   make clean

include ../../toolchain.mk

ROOT     := $(abspath ../..)
UAPI     := $(ROOT)/include/uapi
BUILD    := build
OBJDIR   := $(BUILD)/obj
GCCINC   := $(shell $(CC) -m32 -print-file-name=include)
LIBGCC   := $(shell $(CC) -m32 -print-libgcc-file-name)
NM       := $(CROSS)nm

CFLAGS   := -m32 -march=i686 -std=c99 -O2 -g \
            -ffreestanding -fno-builtin -nostdinc -Iinclude -I$(UAPI) -isystem $(GCCINC) \
            -fno-pie -fno-stack-protector -fno-asynchronous-unwind-tables \
            -fno-strict-aliasing -fno-tree-loop-distribute-patterns \
            -ffunction-sections -fdata-sections \
            -Wall -Wextra -Werror -MMD -MP
ASFLAGS  := -m32 -c

SRCS     := $(sort $(wildcard src/*/*.c))
ASRCS    := $(sort $(wildcard src/*/*.s))
OBJS     := $(SRCS:src/%.c=$(OBJDIR)/%.o) $(ASRCS:src/%.s=$(OBJDIR)/%.o)
CRT      := $(BUILD)/crt1.o $(BUILD)/crti.o $(BUILD)/crtn.o

# Helpers from libgcc (64-bit division...) are copied into libc.a, so a
# program linked by a compiler without libgcc (tcc) still finds them.
LIBGCC_OBJS := _udivdi3.o _divdi3.o _umoddi3.o _moddi3.o _udivmoddi4.o _divmoddi4.o \
               _ashldi3.o _ashrdi3.o _lshrdi3.o _muldi3.o _negdi2.o _cmpdi2.o _ucmpdi2.o \
               _clzsi2.o _ctzsi2.o _clzdi2.o _ctzdi2.o _popcountsi2.o _popcountdi2.o \
               _paritysi2.o _paritydi2.o _ffssi2.o _ffsdi2.o _bswapsi2.o _bswapdi2.o
GCCDIR   := $(OBJDIR)/libgcc

# The same sources for the shared library
SO_OBJS  := $(OBJS:$(OBJDIR)/%=$(OBJDIR)/pic/%)
SO_FLAGS := -fPIC -DSHARED

.PHONY: all
all: $(BUILD)/libc.so.1 $(BUILD)/libc.a $(BUILD)/libm.a $(BUILD)/libpthread.a $(BUILD)/libdl.a $(CRT)

$(OBJDIR)/pic/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(filter-out -fno-pie,$(CFLAGS)) $(SO_FLAGS) -c $< -o $@

$(OBJDIR)/pic/%.o: src/%.s
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) $< -o $@

$(OBJDIR)/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJDIR)/%.o: src/%.s
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) $< -o $@

$(BUILD)/%.o: crt/%.s
	@mkdir -p $(BUILD)
	$(CC) $(ASFLAGS) $< -o $@

$(GCCDIR)/.stamp: $(LIBGCC)
	@mkdir -p $(GCCDIR)
	cd $(GCCDIR) && for o in $(LIBGCC_OBJS); do $(AR) x $(LIBGCC) $$o 2>/dev/null || true; done
	touch $@

$(BUILD)/libc.a: $(OBJS) $(GCCDIR)/.stamp
	$(call color_text,92,"[LIBC] Creazione di libc.a")
	rm -f $@
	$(AR) rcs $@ $(OBJS) $$(ls $(GCCDIR)/*.o 2>/dev/null)

# Its functions call each other directly, but its variables may be in the program (R_386_COPY).
# lib/libc.so is what -lc finds on this machine
$(BUILD)/libc.so.1: $(SO_OBJS)
	$(call color_text,92,"[LIBC] Creazione di libc.so.1")
	$(LD) -m elf_i386 -shared -soname libc.so.1 -e _dlstart -Bsymbolic-functions --hash-style=gnu \
		-z defs -z text -z now -z relro -z noexecstack --build-id=none --gc-sections \
		$(SO_OBJS) $(LIBGCC) -o $@
	@mkdir -p $(BUILD)/lib
	ln -sf ../libc.so.1 $(BUILD)/lib/libc.so

$(BUILD)/libm.a $(BUILD)/libpthread.a $(BUILD)/libdl.a: $(OBJDIR)/libm_stub.o
	rm -f $@
	$(AR) rcs $@ $<

# math and threads live in libc.a; the others only exist for -lm, -lpthread and -ldl
$(OBJDIR)/libm_stub.o:
	@mkdir -p $(OBJDIR)
	printf 'int __butos_libm_stub;\n' > $(OBJDIR)/libm_stub.c
	$(CC) $(CFLAGS) -c $(OBJDIR)/libm_stub.c -o $@

# ---- install ----

DESTDIR ?= $(ROOT)/build/sysroot

.PHONY: install
install: all
	$(call color_text,92,"[LIBC] Installazione in $(DESTDIR)/usr")
	mkdir -p $(DESTDIR)/usr/include/butos $(DESTDIR)/usr/lib
	cp -R include/. $(DESTDIR)/usr/include/
	cp $(UAPI)/butos/*.h $(DESTDIR)/usr/include/butos/
	for f in libc.a libm.a libpthread.a libdl.a crt1.o crti.o crtn.o; do \
		cp $(BUILD)/$$f $(DESTDIR)/usr/lib/$$f && $(STRIP) --strip-debug $(DESTDIR)/usr/lib/$$f; \
	done
	mkdir -p $(DESTDIR)/lib $(DESTDIR)/usr/bin
	cp $(BUILD)/libc.so.1 $(DESTDIR)/lib/libc.so.1
	$(STRIP) $(DESTDIR)/lib/libc.so.1
	chmod 755 $(DESTDIR)/lib/libc.so.1
	ln -sf libc.so.1 $(DESTDIR)/lib/ld-butos.so.1
	ln -sf ../../lib/libc.so.1 $(DESTDIR)/usr/bin/ldd

# ---- host tests ----

include hosttest/hosttest.mk

.PHONY: clean
clean:
	rm -rf $(BUILD)

-include $(OBJS:.o=.d) $(SO_OBJS:.o=.d)
