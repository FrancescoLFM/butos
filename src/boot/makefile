include ../../toolchain.mk

FLAGS = -Wall -Wextra -Werror
FLAGS += -fno-pie -m32
FLAGS += -g
FLAGS += -I../. -I../../include/uapi

CFLAGS = $(FLAGS)
CFLAGS += -MMD -MP
CFLAGS += -ffreestanding -nostdlib -fno-stack-protector -std=c99 -mgeneral-regs-only

LDSCRIPT = boot.ld

SOURCES_C = startk.c ../cpu/paging.c
SOURCES_ASM = ../cpu/apaging.s

OBJECTS_C = $(SOURCES_C:.c=.o)
OBJECTS_ASM = $(SOURCES_ASM:.s=.o)

OBJECTS = $(OBJECTS_C) $(OBJECTS_ASM)
EXECUTABLE = boot
BINARY = boot.bin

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
	$(call color_text,32,"[BOOTLOADER] Compilazione terminata")
	$(OBJCOPY) -O binary -S $< $@
	$(OBJCOPY) --only-keep-debug $< $(DEBUG_FILE)
	$(call color_text,32,"[BOOTLOADER] Generazione del binario terminata")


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
