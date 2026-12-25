include ../toolchain.mk

QEMU = qemu-system-x86_64

FLAGS = -Wall -Wextra -Werror
FLAGS += -fno-pie -m32
FLAGS += -g
FLAGS += -I. -I../include/uapi

CFLAGS = $(FLAGS)
CFLAGS += -MMD -MP
CFLAGS += -ffreestanding -nostdlib -fno-stack-protector -std=c99 -mgeneral-regs-only

# Keyboard layout at boot (src/drivers/keymaps.h), changed at runtime by the keymap syscall
KEYMAP ?= it
CFLAGS += -DKEYMAP_DEFAULT='"$(KEYMAP)"'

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

.PHONY=all
all: $(SOURCES_C) $(SOURCES_ASM) $(BINARY)

.c.o:
	$(CC) $(CFLAGS) -c $< -o $@

.s.o:
	$(CC) $(FLAGS) -c $< -o $@


$(EXECUTABLE): $(OBJECTS)
	$(CC) $(CFLAGS) $^ -o $@ -T $(LDSCRIPT)


$(BINARY): $(EXECUTABLE)
	$(call color_text,32,"[BUTOS] Compilazione terminata")
	$(OBJCOPY) --only-keep-debug $< $(DEBUG_FILE)
	$(OBJCOPY) -O binary -S $< $@
	$(call color_text,32,"[BUTOS] Generazione del binario terminata")


.PHONY=clean
clean:
	-rm -f $(OBJECTS) $(OBJECTS_C:.o=.d)
	-rm -f $(EXECUTABLE)
	-rm -f $(BINARY)
	-rm -f $(DEBUG_FILE)

.PHONY=disass
disass:
	$(OBJDUMP) -mi386 -d $(EXECUTABLE)

-include $(OBJECTS_C:.o=.d)
