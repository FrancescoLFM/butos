include toolchain.mk
include layout.mk

INITDIR	= init
ISODIR	= src

INIT  	= $(INITDIR)/boot.bin
ISO		= $(ISODIR)/butos.bin

BINDIR	= bin
BINFILE	= $(BINDIR)/boot.bin

BOOTDIR = $(ISODIR)/boot/
BOOTFILE = $(BOOTDIR)/boot.bin

QEMUDIR = qemu
IMG		= $(QEMUDIR)/vhdd.img
TARGET	= $(IMG)
SIZE	= 200K
FORMAT  = raw
# User mode network: the guest gets 10.0.2.15 by DHCP and reaches the outside
# through the host. FWD lists ports of the host forwarded to the guest, e.g.
# make run FWD="tcp:127.0.0.1:8080-:80 tcp:127.0.0.1:2323-:23"
# (without the address the port would be open to the network of the host)
FWD     =
comma   := ,
space   := $(subst ,, )
VMNET   = -netdev user,id=n0$(subst $(space),,$(foreach f,$(FWD),$(comma)hostfwd=$(f))) -device e1000,netdev=n0
# RDRAND, off in the default CPU, feeds the random numbers of the guest
# Video card: std, cirrus, vmware, virtio...
VGA    ?= std
# Monitor of the std card, make run RES=1920x1080 (without it QEMU's own, 1280x800)
RES     = $(if $(FULL),$(HOSTRES))
# make run FULL=1: full screen (Ctrl+Alt+F leaves it), at the resolution of this
# machine's screen where it is easy to know (Linux), else give RES as well
FULL    =
HOSTRES = $(shell for c in /sys/class/drm/card*-*; do \
	[ "$$(cat $$c/enabled 2>/dev/null)" = enabled ] && head -n 1 $$c/modes && break; done)
VMFULL  = $(if $(FULL),-full-screen)
VMRES   = $(if $(RES),-global VGA.xres=$(word 1,$(subst x, ,$(RES))) -global VGA.yres=$(word 2,$(subst x, ,$(RES))))
# make run USB=xhci: keyboard and tablet (a mouse that the window doesn't have to
# grab) on a USB controller, one of these
USB     =
usb_xhci = qemu-xhci
usb_ehci = usb-ehci
usb_ohci = pci-ohci
usb_uhci = piix3-usb-uhci
usbargs = -device $(usb_$(USB)),id=usb -device usb-kbd,bus=usb.0 -device usb-tablet,bus=usb.0
VMUSB   = $(if $(USB),$(usbargs))
VMARGS	= -cpu qemu64,+rdrand -vga $(VGA) $(VMRES) -serial stdio -device piix3-ide,id=ide -drive id=disk,file=$(IMG),format=$(FORMAT),if=none -device ide-hd,drive=disk,bus=ide.0 -m 2G $(VMNET) $(VMUSB)

DBG    ?= gdb
DBGSYM  = src/butos
DBGSCR  = scripts/butos.gdb

USERDIR = userland
TESTDIR = tests

# Staging tree copied as-is on the root filesystem (every component installs here)
SYSROOT = build/sysroot
SYSDIRS = bin sbin usr/bin usr/include usr/lib usr/share usr/sbin etc tmp dev proc run root home var/log

.PHONY: all
all:
	$(call color_text,91,"[MAKE] Compilazione del bootloader butos")
	$(MAKE) -C $(BOOTDIR)
	$(call color_text,91,"[MAKE] Compilazione del kernel butos")
	$(MAKE) -C $(ISODIR)
	$(call color_text,91,"[MAKE] Compilazione del bootloader in real mode")
	$(MAKE) -C $(INITDIR)
	$(MAKE) $(TARGET)
	$(MAKE) root
	$(MAKE) compdb

# compile_commands.json for editor completion (VS Code C/C++, clangd)
.PHONY: compdb
compdb:
	$(call color_text,91,"[MAKE] Generazione di compile_commands.json")
	python3 scripts/compile_commands.py

# Separate target (run in a sub-make): the layout in layout.mk depends on
# the binaries built above, and a recipe is expanded before it runs.
.PHONY: root
root:
	$(call color_text,91,"[MAKE] Preparazione del sysroot")
	rm -rf $(SYSROOT)
	for d in $(SYSDIRS); do mkdir -p $(SYSROOT)/$$d; done
	$(call color_text,91,"[MAKE] Compilazione di libc e programmi")
	$(MAKE) -C $(USERDIR) install DESTDIR=$(CURDIR)/$(SYSROOT)
	if [ -d ports/build/image ]; then cp -R ports/build/image/. $(SYSROOT)/; fi
	if [ -d rootfs ]; then cp -R rootfs/. $(SYSROOT)/; fi
	$(call color_text,91,"[MAKE] Creazione del filesystem ext2")
# In a new file: a machine that is running goes on with the old one
	dd if=$(BINFILE) of=$(IMG).new
	python3 scripts/mkext2.py -s $(ROOT_MB) -t scripts/perms.table $(IMG).new $(ROOT_LBA) $(SYSROOT)
	mv -f $(IMG).new $(IMG)

# The X server and its first programs (doc/xorg.md), downloaded and built by ports/port:
# "make xorg" once, after "make"; from then on they are in every image, until
# "ports/port clean"
XORG = xorg-server xkeyboard-config font-alias xinit xauth twm xsetroot setxkbmap xrandr xeyes xclock xterm

.PHONY: xorg
xorg:
	$(call color_text,91,"[MAKE] Compilazione di X")
	$(MAKE) -C $(USERDIR)/libc
	ports/port build $(XORG)
	$(MAKE) $(TARGET)
	$(MAKE) root

# The Xfce desktop with all that it takes, the X server too (doc/xfce.md): startxfce4
.PHONY: xfce
xfce:
	$(call color_text,91,"[MAKE] Compilazione di Xfce")
	$(MAKE) -C $(USERDIR)/libc
	ports/port build xfce
	$(MAKE) $(TARGET)
	$(MAKE) root

$(TARGET): $(BINFILE)
	$(call color_text,91,"[MAKE] Generazione del disco avviabile")
	mkdir -p $(QEMUDIR)
	rm -f $@
	qemu-img create -f $(FORMAT) $@ $(SIZE)
	dd if=$(BINFILE) of=$@ conv=notrunc


$(BINFILE): $(ISO) $(INIT)
	$(call color_text,91,"[MAKE] Generazione dell eseguibile complessivo")
	mkdir -p bin
	dd seek=0 bs=512 count=2 conv=notrunc if=$(INIT) of=$@
	dd seek=$(STAGE2_LBA) bs=512 conv=notrunc if=$(BOOTFILE) of=$@
	dd seek=$(KERNEL_LBA) bs=512 conv=notrunc if=$(ISO) of=$@

.PHONY: book
book: book/node_modules
	$(call color_text,91,"[MAKE] Controllo e compilazione del libro")
	python3 scripts/check_book.py
	cd book && npm run build

# The book in a browser, rebuilt at every change
.PHONY: book-serve
book-serve: book/node_modules
	cd book && npm run dev

book/node_modules: book/package-lock.json
	cd book && npm ci
	touch $@

.PHONY: silent
silent:
	@make -s 2>/dev/null

.PHONY: clean
clean:
	$(call color_text,91,"[MAKE] Pulizia dei file di compilazione nel kernel bootloader")
	$(MAKE) -C $(BOOTDIR) clean
	$(call color_text,91,"[MAKE] Pulizia dei file di compilazione nel kernel")
	$(MAKE) -C $(ISODIR) clean
	$(call color_text,91,"[MAKE] Pulizia dei file di compilazione nel bootloader")
	$(MAKE) -C $(INITDIR) clean
	$(call color_text,91,"[MAKE] Rimozione del disco generato")
	rm -f $(TARGET) $(BINFILE) qemu/fat_part.img qemu/test.img
	rm -rf build
	$(MAKE) -C $(USERDIR) clean
	$(MAKE) -C $(TESTDIR) clean

# Boots a copy of the image headless with tests/ installed and /etc/rc
# replaced by tests/rc.test, checks the serial output (scripts/run_tests.sh)
.PHONY: test
test: all
	$(call color_text,91,"[MAKE] Compilazione dei test")
	$(MAKE) -C $(TESTDIR) ROOT=$(CURDIR)
	$(call color_text,91,"[MAKE] Esecuzione dei test")
	ROOT_LBA=$(ROOT_LBA) sh scripts/run_tests.sh

# I driver USB su tutti i controller che QEMU sa emulare
.PHONY: test-usb
test-usb: all
	ROOT_LBA=$(ROOT_LBA) python3 scripts/test_usb.py $(CASES)

.PHONY: run
run:
	qemu-system-x86_64 $(VMARGS) $(VMFULL)

.PHONY: vnc
vnc:
	qemu-system-x86_64 $(VMARGS) -vnc :0

.PHONY: disass
disass:
	$(MAKE) -C $(ISODIR) disass

.PHONY: debug
debug:
	@echo "- - - Si consiglia di non utilizzare nessuna ottimizzazione per far funzionare gdb al meglio - - -"
	qemu-system-x86_64 -s -S $(VMARGS) &
	$(DBG) -q -s $(DBGSYM) -x $(DBGSCR)
	killall qemu-system-x86_64
