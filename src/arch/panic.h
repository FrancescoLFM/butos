#ifndef ARCH_PANIC_H
#define ARCH_PANIC_H

#include <include/def.h>
#include <arch/idt.h>

/* Prints the message and a backtrace on the console and the serial port, then halts
   (under QEMU with isa-debug-exit, as in make test, it also exits the emulator) */
__noreturn void panic(const char *fmt, ...);
/* Same for an unexpected CPU exception in kernel mode, with its registers */
__noreturn void panic_trap(struct trapframe *tf, const char *what);

#define KASSERT(cond) \
    do { if (!(cond)) panic("assertion failed: %s (%s:%d)", #cond, __FILE__, __LINE__); } while (0)

#endif
