#ifndef _LIBC_LDSO_H
#define _LIBC_LDSO_H

#include <elf.h>

/* The dynamic linker, for the rest of the libc (ldso/dynlink.c; nothing to do in ldso/static.c) */

/* Constructors of the libraries and of the program, and their destructors */
void __dl_start_program(void);
void __dl_end_program(void);

/* fork takes the lock, parent and child leave it */
void __dl_lock(void);
void __dl_unlock(void);

/* Program headers of a static program, from the auxiliary vector */
extern const Elf32_Phdr *__program_phdr;
extern int __program_phnum;

#endif
