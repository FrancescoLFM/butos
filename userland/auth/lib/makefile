# libauth.a: code shared by the programs about users (see auth.h). userland/makefile treats
# every directory with a makefile as a program: install does nothing here.
include ../../mk/libc.mk

SRCS   := $(sort $(wildcard *.c))
OBJS   := $(SRCS:.c=.o)
CFLAGS ?= -O2 -g
CFLAGS += -std=gnu99 $(BUTOS_CFLAGS) -Wall -Wextra -Werror -MMD -MP

.PHONY: all
all: libauth.a

libauth.a: $(OBJS)
	rm -f $@
	$(AR) rcs $@ $(OBJS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

.PHONY: install
install: all

.PHONY: clean
clean:
	rm -f libauth.a $(OBJS) $(OBJS:.o=.d)

-include $(OBJS:.o=.d)
