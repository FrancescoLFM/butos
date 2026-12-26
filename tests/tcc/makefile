# TinyCC test suite (/test/tcc): C test programs (tests/lib/prog.h) that
# drive the installed /usr/bin/tcc on the sources in data/. Also installs
# a subset of tcc's tests/tests2 (data/tests2, run by the t2a..t2d batches of
# t2.c) and tcc's own sources (data/self, for the self-hosting test).
ROOT ?= $(abspath ../..)
include $(ROOT)/userland/mk/libc.mk

PORT    = $(ROOT)/ports/tinycc
T2SRC   = $(PORT)/src/tests/tests2
DEST    = $(ROOT)/build/tests/tcc
CFLAGS  = -O2 -g -std=gnu99 $(BUTOS_CFLAGS) -I$(ROOT)/tests/lib -Wall -Wextra -Werror -MMD -MP

SIMPLE  = hello sepcomp arlib run cpp mathio posix c99 errors selfhost
NBATCH  = 4
BATCHES = t2a t2b t2c t2d
TESTS   = $(SIMPLE) $(BATCHES)

# tests2 cases that need what butos or this configuration lacks: bounds
# checker/backtraces (112-117 126 132), -dt snippet runs (60 96 125 128 158),
# two-file tests (104 120), pthread/TLS/shared libraries (106 124 144-148),
# other architectures (138-141 145), eh_frame checks (159 160), gcc-only
# expectations (34 156), 32-bit non-Windows bitfield layout (95)
T2SKIP  = 34 60 95 96 104 106 112 113 114 115 116 117 120 124 125 126 128 132 \
          138 139 140 141 144 145 146 147 148 156 158 159 160
T2ALL   = $(notdir $(basename $(wildcard $(T2SRC)/[0-9][0-9]_*.expect $(T2SRC)/[0-9][0-9][0-9]_*.expect)))
T2      = $(filter-out $(addsuffix _%,$(T2SKIP)),$(T2ALL))

.PHONY: all
all: $(TESTS)

%: %.c

$(SIMPLE): %: %.o $(LIBC_B)/libc.a $(LDSCRIPT)
	$(call BUTOS_LINK,$<,$@)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

t2a.o: BATCH = 0
t2b.o: BATCH = 1
t2c.o: BATCH = 2
t2d.o: BATCH = 3
$(BATCHES:=.o): t2.c
	$(CC) $(CFLAGS) -DBATCH=$(BATCH) -DNBATCH=$(NBATCH) -c t2.c -o $@

$(BATCHES): %: %.o $(LIBC_B)/libc.a $(LDSCRIPT)
	$(call BUTOS_LINK,$<,$@)

.PHONY: install
install: all
	$(MAKE) -C $(PORT) ROOT=$(ROOT) selfsrc
	rm -rf $(DEST)
	mkdir -p $(DEST)/data/tests2 $(DEST)/data/self
	cp $(TESTS) $(DEST)/
	$(STRIP) --strip-debug $(addprefix $(DEST)/,$(TESTS))
	cp -R data/. $(DEST)/data/
	for t in $(T2); do cp $(T2SRC)/$$t.c $(T2SRC)/$$t.expect $(DEST)/data/tests2/ || exit 1; done
	cp $(T2SRC)/*.h $(DEST)/data/tests2/
	cp $(PORT)/build/selfsrc/* $(DEST)/data/self/

.PHONY: clean
clean:
	rm -f $(TESTS) *.o *.d

.SECONDARY:
-include *.d
