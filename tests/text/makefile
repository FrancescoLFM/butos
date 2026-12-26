# Text tools suite: one program per tests/text/*.c (shared helpers in
# tt.h), helper programs in bin/ and fixtures in data/ (the runner skips
# subdirectories). Like tests/lib/suite.mk, plus the bin/ helpers.
ROOT ?= $(abspath ../..)
include $(ROOT)/userland/mk/libc.mk

DEST    = $(ROOT)/build/tests/text
TESTS   = $(patsubst %.c,%,$(wildcard *.c))
HELPERS = $(patsubst %.c,%,$(wildcard bin/*.c))
CFLAGS  = -O2 -g -std=gnu99 $(BUTOS_CFLAGS) -I$(ROOT)/tests/lib -Wall -Wextra -Werror -MMD -MP

.PHONY: all
all: $(TESTS) $(HELPERS)

%: %.c

%: %.o $(LIBC_B)/libc.a $(LDSCRIPT)
	$(call BUTOS_LINK,$<,$@)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

.PHONY: install
install: all
	rm -rf $(DEST)
	mkdir -p $(DEST)/bin
	cp $(TESTS) $(DEST)/
	$(STRIP) --strip-debug $(addprefix $(DEST)/,$(TESTS))
	cp $(HELPERS) $(DEST)/bin/
	cp -R data $(DEST)/data

.PHONY: clean
clean:
	rm -f $(TESTS) $(HELPERS) *.o *.d bin/*.o bin/*.d

.SECONDARY:
-include *.d bin/*.d
