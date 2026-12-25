PROG = test
include ../cu.mk

# The same binary is installed as "[" (it then requires a closing "]")
install: install-bracket
.PHONY: install-bracket
install-bracket: $(PROG)
	mkdir -p $(DESTDIR)$(INSTALL_DIR)
	cp $(PROG) '$(DESTDIR)$(INSTALL_DIR)/['
	if [ "$(STRIP_ON_INSTALL)" = 1 ]; then $(STRIP) '$(DESTDIR)$(INSTALL_DIR)/['; fi
