# Libc test suite: one program per tests/libc/*.c (names of at most 8
# characters), linked against the butos libc; helpers run by the tests live
# in bin/ and data files in data/ (the runner skips subdirectories).
ROOT ?= $(abspath ../..)
include $(ROOT)/userland/mk/libc.mk

DEST    = $(ROOT)/build/tests/libc
TESTS   = $(patsubst %.c,%,$(wildcard *.c))
HELPERS = $(patsubst %.c,%,$(wildcard bin/*.c))
CASES   = $(ROOT)/userland/libc/hosttest

CFLAGS  = -O2 -g -std=gnu99 $(BUTOS_CFLAGS) -I$(CASES) -Wall -Wextra -Werror -MMD -MP

.PHONY: all
all: $(TESTS) $(HELPERS)

# No built-in "%: %.c" rule: every program links the libc
%: %.c

%: %.o $(LIBC_B)/libc.a $(LDSCRIPT)
	$(call BUTOS_LINK,$<,$@)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

# pure: the host test cases, run on butos
pure: pure.o cases.o $(LIBC_B)/libc.a $(LDSCRIPT)
	$(call BUTOS_LINK,pure.o cases.o,$@)

cases.o: $(CASES)/cases.c
	$(CC) $(CFLAGS) -c $< -o $@

.PHONY: install
install: all
	rm -rf $(DEST)
	mkdir -p $(DEST)/bin $(DEST)/data
	cp $(TESTS) $(DEST)/
	$(STRIP) --strip-debug $(addprefix $(DEST)/,$(TESTS))
	cp $(HELPERS) $(DEST)/bin/
	cp data/* $(DEST)/data/

.PHONY: clean
clean:
	rm -f $(TESTS) $(HELPERS) *.o *.d bin/*.o bin/*.d

.SECONDARY:
-include *.d bin/*.d
