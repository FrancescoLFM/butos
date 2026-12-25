# Temporary /sbin/init: self-contained (own crt0, raw system calls), no libc.
include ../../toolchain.mk

ROOT    ?= $(abspath ../..)
DESTDIR ?= $(ROOT)/build/sysroot

CFLAGS  = -Wall -Wextra -Werror -m32 -std=c99 -O2 -ffreestanding -nostdlib -fno-pie -fno-stack-protector \
          -fno-asynchronous-unwind-tables -I$(ROOT)/include/uapi -MMD -MP
LDFLAGS = -nostdlib -static -Wl,--build-id=none

OBJECTS = crt0.o init.o

.PHONY: all
all: init

init: $(OBJECTS)
	$(CC) -m32 $(LDFLAGS) $(OBJECTS) -o $@ -lgcc

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

%.o: %.s
	$(CC) -m32 -c $< -o $@

.PHONY: install
install: init
	mkdir -p $(DESTDIR)/sbin
	cp init $(DESTDIR)/sbin/init

.PHONY: clean
clean:
	rm -f init $(OBJECTS) $(OBJECTS:.o=.d)

-include $(OBJECTS:.o=.d)
