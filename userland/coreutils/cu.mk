# Common makefile of the coreutils: a utility's makefile is just
#
#   PROG = ls
#   include ../cu.mk
#
# Installs into /bin and links libcu.a (lib/), built first if needed.
CU_DIR      := $(dir $(lastword $(MAKEFILE_LIST)))
INSTALL_DIR ?= /bin
LDLIBS      += $(CU_DIR)lib/libcu.a
EXTRA_CFLAGS += -I$(CU_DIR)lib

include $(CU_DIR)../mk/prog.mk

$(PROG): $(CU_DIR)lib/libcu.a

.PHONY: cu-lib
$(CU_DIR)lib/libcu.a: cu-lib
	$(MAKE) -C $(CU_DIR)lib

cu-lib:
