PROG = grep
include ../../mk/prog.mk

# egrep and fgrep are links: grep checks argv[0]
install: install-aliases
.PHONY: install-aliases
install-aliases: $(PROG)
	mkdir -p $(DESTDIR)$(INSTALL_DIR)
	for a in egrep fgrep; do ln -sf $(PROG) $(DESTDIR)$(INSTALL_DIR)/$$a || exit 1; done
