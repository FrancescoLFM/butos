# libcu.a: code shared by the coreutils (see cu.h). userland/makefile treats
# every directory with a makefile as a program: install does nothing here.
include ../../mk/libc.mk

SRCS   := $(sort $(wildcard *.c))
OBJS   := $(SRCS:.c=.o)
CFLAGS ?= -O2 -g
CFLAGS += -std=gnu99 $(BUTOS_CFLAGS) -Wall -Wextra -Werror -MMD -MP

.PHONY: all
all: libcu.a

libcu.a: $(OBJS)
	rm -f $@
	$(AR) rcs $@ $(OBJS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

.PHONY: install
install: all

.PHONY: clean
clean:
	rm -f libcu.a $(OBJS) $(OBJS:.o=.d)

-include $(OBJS:.o=.d)
