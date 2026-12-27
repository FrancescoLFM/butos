# Dynamic linker suite: tests/dl/*.c are the tests, linked with the shared
# libc and the libraries of lib/, bin/ are programs they start.
#   lib/one.c  -> lib/libone.so.1 (needs libtwo.so.1)     linked with the tests
#   lib/two.c  -> lib/libtwo.so.1
#   lib/plug*.c, lib/bad*.c -> lib/plug*.so               for dlopen
ROOT ?= $(abspath ../..)
include $(ROOT)/userland/mk/libc.mk

DEST    = $(ROOT)/build/tests/dl
TESTS   = $(patsubst %.c,%,$(wildcard *.c))
PLUGINS = $(patsubst %.c,%.so,$(wildcard lib/plug*.c lib/bad*.c))
LIBS    = lib/libone.so.1 lib/libtwo.so.1
BINS    = bin/hello bin/pie bin/static bin/where bin/lost bin/nointerp

CFLAGS  = -O2 -g -std=gnu99 $(BUTOS_CFLAGS) -I$(ROOT)/tests/lib -I$(ROOT)/tests/auth -I. -Wall -Wextra -Werror -MMD -MP
PICFLAGS = $(filter-out -fno-pie,$(CFLAGS)) $(BUTOS_PIC)

.PHONY: all
all: $(TESTS) $(PLUGINS) $(BINS)

%: %.c

lib/%.o: lib/%.c
	$(CC) $(PICFLAGS) -c $< -o $@

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

# Where the libraries are is written in the test programs ($ORIGIN: next to them)
RPATH = -Wl,-rpath,'$$ORIGIN/lib'

lib/libtwo.so.1: lib/two.o $(LIBC_B)/libc.so.1
	$(call BUTOS_LINK_SO,lib/two.o,$@,libtwo.so.1)

lib/libone.so.1: lib/one.o lib/libtwo.so.1
	$(call BUTOS_LINK_SO,lib/one.o lib/libtwo.so.1,$@,libone.so.1)

# --undefined is what lets them have symbols that nobody defines
lib/%.so: lib/%.o lib/libtwo.so.1
	$(call BUTOS_LINK_SO,$< $(NEEDS),$@,$(notdir $@))

# Needs a library that is taken away
lib/badneed.so: NEEDS = lib/libgone.so.1
lib/badneed.so: lib/libgone.so.1
lib/libgone.so.1: lib/two.o
	$(call BUTOS_LINK_SO,lib/two.o,$@,libgone.so.1)

$(TESTS): %: %.o $(LIBS)
	$(call BUTOS_LINK_DYN,$< $(RPATH) -Wl$(comma)-rpath-link$(comma)lib $(LIBS),$@)
comma := ,

bin/hello bin/where: bin/%: bin/%.o $(LIBS)
	$(call BUTOS_LINK_DYN,$< -Wl$(comma)-rpath-link$(comma)lib lib/libone.so.1,$@)

bin/lost: bin/hello.o lib/libgone.so.1 $(LIBS)
	$(call BUTOS_LINK_DYN,bin/hello.o -Wl$(comma)-rpath-link$(comma)lib -Wl$(comma)--no-as-needed lib/libone.so.1 lib/libgone.so.1,$@)

bin/pie.o: bin/pie.c
	$(CC) $(filter-out -fno-pie,$(CFLAGS)) -fPIE -c $< -o $@

bin/pie: bin/pie.o
	$(CC) $(filter-out -no-pie,$(BUTOS_DYNFLAGS)) -Wl,-pie $(BUTOS_CRT_BEGIN) $< $(LIBC_B)/libc.so.1 $(LIBGCC) $(BUTOS_CRT_END) -o $@

bin/static: bin/pie.o
	$(call BUTOS_LINK,$<,$@)

bin/nointerp: bin/pie.o
	$(CC) $(BUTOS_DYNFLAGS) -Wl,-dynamic-linker,/lib/none.so $(BUTOS_CRT_BEGIN) $< $(LIBC_B)/libc.so.1 $(LIBGCC) $(BUTOS_CRT_END) -o $@

.PHONY: install
install: all
	rm -rf $(DEST)
	mkdir -p $(DEST)/lib $(DEST)/bin
	cp $(TESTS) $(DEST)/
	cp $(BINS) $(DEST)/bin/
	cp $(LIBS) $(PLUGINS) $(DEST)/lib/
	$(STRIP) $(addprefix $(DEST)/,$(TESTS)) $(DEST)/lib/* $(DEST)/bin/*

.PHONY: clean
clean:
	rm -f $(TESTS) $(BINS) *.o *.d bin/*.o bin/*.d lib/*.o lib/*.d lib/*.so lib/*.so.1

.SECONDARY:
-include *.d bin/*.d lib/*.d
