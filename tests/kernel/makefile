# Kernel test suite: one raw-syscall program per tests/kernel/*.c (8.3 names),
# helpers run by the tests in bin/ (the runner skips subdirectories).
ROOT ?= $(abspath ../..)
include $(ROOT)/tests/rt/rt.mk

DEST    = $(ROOT)/build/tests/kernel
TESTS   = $(patsubst %.c,%,$(wildcard *.c))
HELPERS = $(patsubst %.c,%,$(wildcard bin/*.c))

# fpu.c uses SSE on purpose
fpu.o: CFLAGS += -msse2 -mfpmath=sse

.PHONY: all
all: $(TESTS) $(HELPERS)

# No built-in "%: %.c" rule: every program links the runtime
%: %.c

%: %.o $(RT_OBJS)
	$(CC) $(LDFLAGS) $< $(RT_OBJS) -o $@ -lgcc

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

.PHONY: install
install: all
	rm -rf $(DEST)
	mkdir -p $(DEST)/bin
	cp $(TESTS) $(DEST)/
	cp $(HELPERS) $(DEST)/bin/

.PHONY: clean
clean:
	rm -f $(TESTS) $(HELPERS) *.o *.d bin/*.o bin/*.d

.SECONDARY:
-include *.d bin/*.d
