# TinyCC, the native C compiler: /usr/bin/tcc, /usr/lib/tcc/{libtcc1.a,
# runmain.o,include/}. The port lives in ports/tinycc (vendored sources,
# butos patches and configuration, see doc/tcc.md); this makefile just
# drives it from the userland build.
ROOT ?= $(abspath ../../..)
PORT  = $(ROOT)/ports/tinycc
PORTMAKE = $(MAKE) -C $(PORT) ROOT=$(ROOT) $(if $(DESTDIR),DESTDIR=$(DESTDIR))

.PHONY: all
all:
	$(PORTMAKE) all

.PHONY: install
install:
	$(PORTMAKE) install

.PHONY: clean
clean:
	$(PORTMAKE) clean
