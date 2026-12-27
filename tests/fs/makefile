# Filesystem and terminal test suite: one raw-syscall program per tests/fs/*.c,
# fsutil.h holds the helpers they share.
ROOT ?= $(abspath ../..)
include $(ROOT)/tests/rt/rt.mk

DEST    = $(ROOT)/build/tests/fs
TESTS   = $(patsubst %.c,%,$(wildcard *.c))


.PHONY: all
all: $(TESTS)

# No built-in "%: %.c" rule: every program links the runtime
%: %.c

%: %.o $(RT_OBJS)
	$(CC) $(LDFLAGS) $< $(RT_OBJS) -o $@ -lgcc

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
