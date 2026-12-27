PROG = wget
INSTALL_DIR = /usr/bin
ROOT ?= $(abspath ../../..)
include $(ROOT)/ports/mbedtls/mbedtls.mk
EXTRA_CFLAGS = -I../include $(MBEDTLS_CFLAGS)
LDLIBS = $(MBEDTLS_LIB)
include ../../mk/prog.mk

$(PROG): $(MBEDTLS_LIB)

# Always asks the port: it knows when its library is out of date
$(MBEDTLS_LIB): FORCE
	$(MAKE) -C $(MBEDTLS_DIR) ROOT=$(ROOT)
.PHONY: FORCE
FORCE:

clean: clean-mbedtls
.PHONY: clean-mbedtls
clean-mbedtls:
	$(MAKE) -C $(MBEDTLS_DIR) ROOT=$(ROOT) clean
