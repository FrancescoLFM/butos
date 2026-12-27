# Common makefile for butos user programs. A program makefile is just:
#
#   PROG = ls
#   include ../../mk/prog.mk
#
# Variables (set before the include):
#   PROG          program name (required)
#   SRCS          sources (default: every *.c in the directory)
#   INSTALL_DIR   install directory inside the sysroot (default: /usr/bin)
#   LDLIBS        extra libraries/objects to link
#   EXTRA_CFLAGS  extra compiler flags
#   STATIC=1      links libc.a: for what must work whatever happens to /lib
#   STRIP_ON_INSTALL=0 keeps the symbols in the installed binary
#
# Targets: all, install (into $(DESTDIR)$(INSTALL_DIR)), clean.

include $(dir $(lastword $(MAKEFILE_LIST)))libc.mk

DESTDIR     ?= $(ROOT)/build/sysroot
INSTALL_DIR ?= /usr/bin
SRCS        ?= $(sort $(wildcard *.c))
OBJS        := $(SRCS:.c=.o)
STRIP_ON_INSTALL ?= 1

CFLAGS ?= -O2 -g
CFLAGS += -std=gnu99 $(BUTOS_CFLAGS) -Wall -Wextra -Werror -MMD -MP $(EXTRA_CFLAGS)

.PHONY: all
all: $(PROG)

ifeq ($(STATIC),1)
$(PROG): $(OBJS) $(LDSCRIPT) $(LIBC_B)/libc.a
	$(call BUTOS_LINK,$(OBJS),$@)
else
$(PROG): $(OBJS) $(LIBC_B)/libc.so.1
	$(call BUTOS_LINK_DYN,$(OBJS),$@)
endif

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

.PHONY: install
install: $(PROG)
	mkdir -p $(DESTDIR)$(INSTALL_DIR)
	cp $(PROG) $(DESTDIR)$(INSTALL_DIR)/$(PROG)
	if [ "$(STRIP_ON_INSTALL)" = 1 ]; then $(STRIP) $(DESTDIR)$(INSTALL_DIR)/$(PROG); fi

.PHONY: clean
clean:
	rm -f $(PROG) $(OBJS) $(OBJS:.o=.d)

-include $(OBJS:.o=.d)
