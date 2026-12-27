# Common makefile of the programs about users: PROG, INSTALL_DIR, then
# include ../auth.mk. Links libauth.a (lib/), built first if needed.
AUTH_DIR     := $(dir $(lastword $(MAKEFILE_LIST)))
LDLIBS       += $(AUTH_DIR)lib/libauth.a
EXTRA_CFLAGS += -I$(AUTH_DIR)lib

include $(AUTH_DIR)../mk/prog.mk

$(PROG): $(AUTH_DIR)lib/libauth.a

.PHONY: auth-lib
$(AUTH_DIR)lib/libauth.a: auth-lib
	$(MAKE) -C $(AUTH_DIR)lib

auth-lib:
