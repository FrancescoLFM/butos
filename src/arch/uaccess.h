#ifndef ARCH_UACCESS_H
#define ARCH_UACCESS_H

#include <include/def.h>
#include <arch/idt.h>

/*
 * Every pointer coming from user space goes through these: the range must
 * lie below USER_END, and a fault on an unmapped address returns -EFAULT
 * instead of panicking (see usercopy.s).
 */

/* Whether [p, p + n) lies in user space */
int user_range_ok(const void *p, size_t n);
/* 0 or -EFAULT */
int copy_from_user(void *dst, const void *usrc, size_t n);
int copy_to_user(void *udst, const void *src, size_t n);
/* Copies a NUL-terminated string of at most size bytes (NUL included): returns its
   length, -EFAULT or -ENAMETOOLONG if it doesn't fit */
long strncpy_from_user(char *dst, const char *usrc, size_t size);

/* Called by the page fault handler: redirects a faulting user copy to its error path */
int uaccess_fixup(struct trapframe *tf);

#endif
