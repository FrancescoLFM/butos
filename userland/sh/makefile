# butosh, the POSIX shell: /bin/sh, also installed as /bin/butosh
PROG        = sh
INSTALL_DIR = /bin
STATIC      = 1
include ../mk/prog.mk

install: install-alias

.PHONY: install-alias
install-alias: $(PROG)
	mkdir -p $(DESTDIR)/bin
	ln -sf $(PROG) $(DESTDIR)/bin/butosh
