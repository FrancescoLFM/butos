# Shared rules of the raw-syscall test programs (no libc): include it after
# setting ROOT. Every program links tests/rt (crt0 + helpers).
include $(ROOT)/toolchain.mk

RT      = $(ROOT)/tests/rt
CFLAGS  = -Wall -Wextra -Werror -m32 -march=i686 -std=c99 -O2 -ffreestanding -fno-builtin -nostdlib -fno-pie \
          -fno-stack-protector -fno-asynchronous-unwind-tables -I$(ROOT)/include/uapi -I$(RT) -MMD -MP
LDFLAGS = -m32 -nostdlib -static -Wl,--build-id=none
RT_OBJS = $(RT)/crt0.o $(RT)/rt.o

$(RT)/crt0.o: $(RT)/crt0.s
	$(CC) -m32 -c $< -o $@

$(RT)/rt.o: $(RT)/rt.c $(RT)/rt.h
	$(CC) $(CFLAGS) -c $< -o $@
