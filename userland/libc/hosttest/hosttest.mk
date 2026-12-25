# Host tests: the portable parts of the libc are compiled for the host with
# its native compiler (cc) and every libc symbol renamed (printf -> b_printf,
# see rename.h, generated from the symbols defined in libc.a), so they can be
# linked next to the host libc, which is used as the oracle.

HOSTCC     ?= cc
HOSTDIR    := $(BUILD)/host
HOSTRES    := $(shell $(HOSTCC) -print-resource-dir 2>/dev/null)
ifneq ($(HOSTRES),)
HOSTSYSINC := -isystem $(HOSTRES)/include
else
HOSTSYSINC := -isystem $(shell $(HOSTCC) -print-file-name=include)
endif

HOST_SRCS  := string/mem.c string/str.c string/strerror.c ctype/ctype.c fp/fp.c \
              stdlib/strtod.c stdlib/strtol.c stdlib/misc.c env/env.c \
              stdio/file.c stdio/io.c stdio/printf.c stdio/scanf.c stdio/misc.c \
              malloc/malloc.c regex/regex.c misc/fnmatch.c misc/getopt.c misc/libgen.c \
              time/time.c wchar/wchar.c locale/locale.c
HOST_OBJS  := $(HOST_SRCS:%.c=$(HOSTDIR)/%.o)

HOST_CFLAGS := -std=c99 -O1 -g -ffreestanding -fno-builtin -nostdinc -Iinclude -I$(UAPI) $(HOSTSYSINC) \
               -include $(HOSTDIR)/rename.h -Wall -Wextra -Werror -Wno-unused-command-line-argument \
               -fno-strict-aliasing -DBUTOS_HOSTTEST -MMD -MP
HOST_NATIVE_CFLAGS := -std=c99 -O1 -g -Wall -Wextra -Werror -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE

.PHONY: hosttest
hosttest: $(HOSTDIR)/hosttest
	$(call color_text,92,"[LIBC] Esecuzione dei test sull host")
	cd $(HOSTDIR) && ./hosttest

# Every global symbol defined by libc.a (libgcc helpers excluded)
$(HOSTDIR)/rename.h: $(BUILD)/libc.a
	@mkdir -p $(HOSTDIR)
	$(NM) -g --defined-only $(BUILD)/libc.a | awk 'NF == 3 { print $$3 }' | sort -u | \
		grep -v -E '^__(u?(div|mod)di3|u?divmoddi4|ashldi3|ashrdi3|lshrdi3|muldi3|negdi2|u?cmpdi2|clz|ctz|popcount|parity|ffs|bswap)' | \
		awk '{ printf "#define %s b_%s\n", $$1, $$1 }' > $@

$(HOSTDIR)/%.o: src/%.c $(HOSTDIR)/rename.h
	@mkdir -p $(dir $@)
	$(HOSTCC) $(HOST_CFLAGS) -c $< -o $@

$(HOSTDIR)/cases.o: hosttest/cases.c hosttest/cases.h $(HOSTDIR)/rename.h
	$(HOSTCC) $(HOST_CFLAGS) -c $< -o $@

$(HOSTDIR)/main.o: hosttest/main.c hosttest/cases.h $(HOSTDIR)/rename.h
	$(HOSTCC) $(HOST_CFLAGS) -c $< -o $@

$(HOSTDIR)/hoststubs.o: hosttest/hoststubs.c
	$(HOSTCC) $(HOST_NATIVE_CFLAGS) -c $< -o $@

$(HOSTDIR)/hosttest: $(HOST_OBJS) $(HOSTDIR)/cases.o $(HOSTDIR)/main.o $(HOSTDIR)/hoststubs.o
	$(HOSTCC) -o $@ $^

-include $(HOST_OBJS:.o=.d) $(HOSTDIR)/cases.d $(HOSTDIR)/main.d
