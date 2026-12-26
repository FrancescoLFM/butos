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
PART	= $(QEMUDIR)/fat_part.img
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
VMARGS	= -cpu qemu64,+rdrand -serial stdio -device piix3-ide,id=ide -drive id=disk,file=$(IMG),format=$(FORMAT),if=none -device ide-hd,drive=disk,bus=ide.0 -m 2G $(VMNET)

DBG    ?= gdb
DBGSYM  = src/butos
DBGSCR  = scripts/butos.gdb

USERDIR = userland
TESTDIR = tests

# Staging tree copied as-is on the FAT32 partition (every component installs here)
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
	$(MAKE) fat
	$(MAKE) compdb

# compile_commands.json for editor completion (VS Code C/C++, clangd)
.PHONY: compdb
compdb:
	$(call color_text,91,"[MAKE] Generazione di compile_commands.json")
	python3 scripts/compile_commands.py

# Separate target (run in a sub-make): the layout in layout.mk depends on
# the binaries built above, and a recipe is expanded before it runs.
.PHONY: fat
fat:
	$(call color_text,91,"[MAKE] Creazione della partizione FAT32")
	rm -f $(PART)
	mkfs.fat -F 32 -s 1 --mbr=y -C $(PART) $(FAT_SIZE_KB)
	$(call color_text,91,"[MAKE] Preparazione del sysroot")
	rm -rf $(SYSROOT)
	for d in $(SYSDIRS); do mkdir -p $(SYSROOT)/$$d; done
	$(call color_text,91,"[MAKE] Compilazione di libc e programmi")
	$(MAKE) -C $(USERDIR) install DESTDIR=$(CURDIR)/$(SYSROOT)
	if [ -d rootfs ]; then cp -R rootfs/. $(SYSROOT)/; fi
	$(call color_text,91,"[MAKE] Copia del sysroot nella partizione")
	mcopy -s -o -i $(PART) $(SYSROOT)/* ::/
	$(call color_text,91,"[MAKE] Proprietari e permessi dei file")
	python3 scripts/fat_perms.py $(PART) $(SYSROOT) scripts/perms.table
	dd if=$(PART) of=$(IMG) bs=512 seek=$(FAT_LBA) conv=notrunc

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
	rm -f $(TARGET) $(BINFILE) $(PART) qemu/test.img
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
	FAT_LBA=$(FAT_LBA) sh scripts/run_tests.sh

.PHONY: run
run:
	qemu-system-x86_64 $(VMARGS)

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
