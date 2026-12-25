# /test/run: runs every test of every suite in /test (see run.c)
ROOT ?= $(abspath ../..)
include $(ROOT)/tests/rt/rt.mk

DEST = $(ROOT)/build/tests

.PHONY: all
all: run

run: run.o $(RT_OBJS)
	$(CC) $(LDFLAGS) run.o $(RT_OBJS) -o $@ -lgcc

run.o: run.c
	$(CC) $(CFLAGS) -c $< -o $@

.PHONY: install
install: run
	mkdir -p $(DEST)
	cp run $(DEST)/run

.PHONY: clean
clean:
	rm -f run run.o run.d

-include run.d
