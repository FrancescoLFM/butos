include ../toolchain.mk

QEMU = qemu-system-x86_64

FLAGS = -Wall -Wextra -Werror
FLAGS += -fno-pie -m32
FLAGS += -g
FLAGS += -I. -I../include/uapi

CFLAGS = $(FLAGS)
CFLAGS += -MMD -MP
CFLAGS += -ffreestanding -nostdlib -fno-stack-protector -std=c99 -mgeneral-regs-only
# Frame pointers keep the panic backtrace working; make OPT=-O0 for debugging with gdb
OPT ?= -O2
CFLAGS += $(OPT) -fno-omit-frame-pointer -fno-strict-aliasing -fno-tree-loop-distribute-patterns
CFLAGS += -fno-asynchronous-unwind-tables

# Keyboard layout at boot (src/drivers/keymaps.h), changed at runtime by the keymap syscall.
# On macOS QEMU gets the two keys that Apple ISO keyboards swap (< and \) swapped:
# it-mac puts them back. Build with KEYMAP=it for a PC keyboard on a Mac.
ifeq ($(UNAME_S),Darwin)
KEYMAP ?= it-mac
else
KEYMAP ?= it
endif
CFLAGS += -DKEYMAP_DEFAULT='"$(KEYMAP)"'

# Video mode at boot, WIDTHxHEIGHT[xBPP] (src/drivers/video/), changed at runtime by fbset.
# "auto": that of the monitor, if it is known. "text": the VGA text screen, no frame buffer
VIDEO ?= auto
CFLAGS += -DVIDEO_DEFAULT='"$(VIDEO)"'

LDSCRIPT = butos.ld

SOURCES_C = $(wildcard *.c */*.c */*/*.c)
SOURCES_C := $(filter-out boot/%,$(SOURCES_C))
SOURCES_ASM = $(filter-out boot/%,$(wildcard *.s */*.s */*/*.s))

OBJECTS_C = $(SOURCES_C:.c=.o)
OBJECTS_ASM = $(SOURCES_ASM:.s=.o)

OBJECTS = $(OBJECTS_C) $(OBJECTS_ASM)
EXECUTABLE = butos
BINARY = butos.bin

DEBUG_FILE = debug.dbg

.PHONY: all
all: $(BINARY)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

%.o: %.s
	$(CC) $(FLAGS) -c $< -o $@

$(EXECUTABLE): $(OBJECTS) $(LDSCRIPT)
	$(CC) $(CFLAGS) $(OBJECTS) -o $@ -T $(LDSCRIPT) -Wl,--no-warn-rwx-segments -lgcc


$(BINARY): $(EXECUTABLE)
	$(call color_text,32,"[BUTOS] Compilazione terminata")
	$(OBJCOPY) --only-keep-debug $< $(DEBUG_FILE)
	$(OBJCOPY) -O binary -S $< $@
	$(call color_text,32,"[BUTOS] Generazione del binario terminata")


.PHONY: clean
clean:
	-rm -f $(OBJECTS) $(OBJECTS_C:.o=.d)
	-rm -f $(EXECUTABLE)
	-rm -f $(BINARY)
	-rm -f $(DEBUG_FILE)

.PHONY: disass
disass:
	$(OBJDUMP) -mi386 -d $(EXECUTABLE)

-include $(OBJECTS_C:.o=.d)
