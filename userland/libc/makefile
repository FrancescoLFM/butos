# Butos libc: libc.a, libm.a and the crt objects in build/.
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

.PHONY: all
all: $(BUILD)/libc.a $(BUILD)/libm.a $(CRT)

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

$(BUILD)/libm.a: $(OBJDIR)/libm_stub.o
	rm -f $@
	$(AR) rcs $@ $<

# math lives in libc.a; libm.a only exists for -lm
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
	for f in libc.a libm.a crt1.o crti.o crtn.o; do \
		cp $(BUILD)/$$f $(DESTDIR)/usr/lib/$$f && $(STRIP) --strip-debug $(DESTDIR)/usr/lib/$$f; \
	done

# ---- host tests ----

include hosttest/hosttest.mk

.PHONY: clean
clean:
	rm -rf $(BUILD)

-include $(OBJS:.o=.d)
