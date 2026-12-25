# texted, the full-screen editor: /usr/bin/texted, also installed as /usr/bin/edit
PROG        = texted
INSTALL_DIR = /usr/bin
include ../mk/prog.mk

install: install-alias

.PHONY: install-alias
install-alias: $(PROG)
	mkdir -p $(DESTDIR)/usr/bin
	cp $(PROG) $(DESTDIR)/usr/bin/edit
	if [ "$(STRIP_ON_INSTALL)" = 1 ]; then $(STRIP) $(DESTDIR)/usr/bin/edit; fi
