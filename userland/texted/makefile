# texted, the full-screen editor: /usr/bin/texted, also installed as /usr/bin/edit
PROG        = texted
INSTALL_DIR = /usr/bin
include ../mk/prog.mk

install: install-alias

.PHONY: install-alias
install-alias: $(PROG)
	mkdir -p $(DESTDIR)/usr/bin
	ln -sf $(PROG) $(DESTDIR)/usr/bin/edit
