# Mbed TLS for butos (see doc/tls.md): builds build/libmbedtls.a, linked by
# the programs that speak TLS (userland/net/wget, tests/net/https). Nothing
# is installed in the sysroot.
#
# The vendored tree src/ is never modified; config/ holds the two
# configuration headers that replace Mbed TLS's own. Programs include
# mbedtls.mk for the matching compiler flags.
#
# Targets: all, clean.

ROOT ?= $(abspath ../..)
include $(ROOT)/userland/mk/libc.mk
include $(ROOT)/ports/mbedtls/mbedtls.mk

TOP  = $(ROOT)/ports/mbedtls
S    = $(TOP)/src
B    = $(TOP)/build
C    = $(S)/tf-psa-crypto

SRCS = $(wildcard $(S)/library/*.c $(C)/core/*.c $(C)/extras/*.c \
                  $(C)/platform/*.c $(C)/utilities/*.c $(C)/drivers/builtin/src/*.c)
OBJS = $(patsubst $(S)/%.c,$(B)/%.o,$(SRCS))

# Vendored code: its own warning set, so no -Wall/-Werror. __unix__ is not
# predefined by the bare-metal compiler
LIB_CFLAGS = -O2 -std=gnu99 $(BUTOS_CFLAGS) $(MBEDTLS_CFLAGS) -D__unix__=1 -MMD -MP \
             -I$(S)/library -I$(C)/core -I$(C)/dispatch -I$(C)/extras -I$(C)/platform \
             -I$(C)/utilities -I$(C)/drivers/builtin/src

.PHONY: all
all: $(MBEDTLS_LIB)

$(MBEDTLS_LIB): $(OBJS)
	rm -f $@
	$(AR) rcs $@ $(OBJS)

$(B)/%.o: $(S)/%.c $(TOP)/makefile $(TOP)/mbedtls.mk
	mkdir -p $(dir $@)
	$(CC) $(LIB_CFLAGS) -c $< -o $@

.PHONY: clean
clean:
	rm -rf $(B)

-include $(OBJS:.o=.d)
