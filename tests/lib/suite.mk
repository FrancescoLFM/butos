# Generic makefile for a test suite of libc-based C programs:
#
#   SUITE = coreutils
#   include ../lib/suite.mk
#
# Every *.c in the suite directory becomes /test/$(SUITE)/<name> (one test
# program each, exit status 0 = pass); data/ is copied to /test/$(SUITE)/data
# (the runner skips subdirectories). tests/lib/prog.h helps running programs.
ROOT ?= $(abspath ../..)
include $(ROOT)/userland/mk/libc.mk

DEST    = $(ROOT)/build/tests/$(SUITE)
TESTS   = $(patsubst %.c,%,$(wildcard *.c))
CFLAGS  = -O2 -g -std=gnu99 $(BUTOS_CFLAGS) -I$(ROOT)/tests/lib -Wall -Wextra -Werror -MMD -MP

.PHONY: all
all: $(TESTS)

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
	$(STRIP) --strip-debug $(addprefix $(DEST)/,$(TESTS))
	if [ -d data ]; then cp -R data $(DEST)/data; fi

.PHONY: clean
clean:
	rm -f $(TESTS) $(TESTS:=.o) $(TESTS:=.d)

-include $(TESTS:=.d)
