# Network test suite: one program per tests/net/*.c (names of at most 8
# characters), linked against the butos libc; net.h holds the helpers they share.
ROOT ?= $(abspath ../..)
include $(ROOT)/userland/mk/libc.mk
include $(ROOT)/ports/mbedtls/mbedtls.mk

DEST    = $(ROOT)/build/tests/net
TESTS   = $(patsubst %.c,%,$(wildcard *.c))

CFLAGS  = -O2 -g -std=gnu99 $(BUTOS_CFLAGS) -Wall -Wextra -Werror -MMD -MP

.PHONY: all
all: $(TESTS)

# No built-in "%: %.c" rule: every program links the libc
%: %.c

%: %.o $(LIBC_B)/libc.a $(LDSCRIPT)
	$(call BUTOS_LINK,$<,$@)

# The TLS server of the HTTPS test
https.o: CFLAGS += $(MBEDTLS_CFLAGS)
https: LDLIBS = $(MBEDTLS_LIB)
https: $(MBEDTLS_LIB)

$(MBEDTLS_LIB): FORCE
	$(MAKE) -C $(MBEDTLS_DIR) ROOT=$(ROOT)
.PHONY: FORCE
FORCE:

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

.PHONY: install
install: all
	rm -rf $(DEST)
	mkdir -p $(DEST)
	cp $(TESTS) $(DEST)/
	$(STRIP) --strip-debug $(addprefix $(DEST)/,$(TESTS))

.PHONY: clean
clean:
	rm -f $(TESTS) *.o *.d

.SECONDARY:
-include *.d
