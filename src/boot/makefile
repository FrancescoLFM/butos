include ../../toolchain.mk

FLAGS = -Wall -Wextra -Werror
FLAGS += -fno-pie -m32
FLAGS += -g

CFLAGS = $(FLAGS)
CFLAGS += -MMD -MP
CFLAGS += -ffreestanding -nostdlib -fno-stack-protector -std=c99 -mgeneral-regs-only -Os

LDSCRIPT = boot.ld

SOURCES_C = startk.c
OBJECTS = $(SOURCES_C:.c=.o)
EXECUTABLE = boot
BINARY = boot.bin

DEBUG_FILE = debug.dbg

.PHONY: all
all: $(BINARY)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

$(EXECUTABLE): $(OBJECTS) $(LDSCRIPT)
	$(CC) $(CFLAGS) $(OBJECTS) -o $@ -T $(LDSCRIPT)

$(BINARY): $(EXECUTABLE)
	$(call color_text,32,"[BOOTLOADER] Compilazione terminata")
	$(OBJCOPY) -O binary -S $< $@
	$(OBJCOPY) --only-keep-debug $< $(DEBUG_FILE)
	$(call color_text,32,"[BOOTLOADER] Generazione del binario terminata")

.PHONY: clean
clean:
	-rm -f $(OBJECTS) $(OBJECTS:.o=.d)
	-rm -f $(EXECUTABLE)
	-rm -f $(BINARY)
	-rm -f $(DEBUG_FILE)

.PHONY: disass
disass:
	$(OBJDUMP) -mi386 -d $(EXECUTABLE)

-include $(OBJECTS:.o=.d)
