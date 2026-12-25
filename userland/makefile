# Builds the libc and every user program, installing them into DESTDIR
# (the sysroot copied onto the FAT32 partition by the top-level makefile).
#
# A program is any directory userland/<prog>/ or userland/<group>/<prog>/
# with a makefile (usually two lines including mk/prog.mk): no list to
# update when adding one.

include ../toolchain.mk

DESTDIR ?= $(CURDIR)/../build/sysroot

PROGDIRS := $(sort $(dir $(wildcard */makefile */*/makefile)))
PROGDIRS := $(filter-out libc/ libc/% mk/ mk/%,$(PROGDIRS))

.PHONY: all
all:
	$(MAKE) -C libc
	for d in $(PROGDIRS); do $(MAKE) -C $$d || exit 1; done

.PHONY: install
install: all
	$(call color_text,36,"[USERLAND] Installazione della libc")
	$(MAKE) -C libc install DESTDIR=$(DESTDIR)
	$(call color_text,36,"[USERLAND] Installazione dei programmi")
	for d in $(PROGDIRS); do $(MAKE) -C $$d install DESTDIR=$(DESTDIR) || exit 1; done

.PHONY: clean
clean:
	$(MAKE) -C libc clean
	for d in $(PROGDIRS); do $(MAKE) -C $$d clean; done
