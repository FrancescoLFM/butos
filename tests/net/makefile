# Network test suite: one program per tests/net/*.c (names of at most 8
# characters), linked against the butos libc; net.h holds the helpers they share.
ROOT ?= $(abspath ../..)
include $(ROOT)/userland/mk/libc.mk

DEST    = $(ROOT)/build/tests/net
TESTS   = $(patsubst %.c,%,$(wildcard *.c))

CFLAGS  = -O2 -g -std=gnu99 $(BUTOS_CFLAGS) -Wall -Wextra -Werror -MMD -MP

.PHONY: all
all: $(TESTS)

# No built-in "%: %.c" rule: every program links the libc
%: %.c

%: %.o $(LIBC_B)/libc.a $(LDSCRIPT)
	$(call BUTOS_LINK,$<,$@)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

.PHONY: install
install: all
	rm -rf $(DEST)
	mkdir -p $(DEST)
	cp $(TESTS) $(DEST)/

.PHONY: clean
clean:
	rm -f $(TESTS) *.o *.d

.SECONDARY:
-include *.d
