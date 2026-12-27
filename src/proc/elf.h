#ifndef PROC_ELF_H
#define PROC_ELF_H

#include <include/def.h>

/* ELF32 structures used by the program loader (proc/exec.c) */

#define EI_NIDENT       16
#define ELFCLASS32      1
#define ELFDATA2LSB     1
#define ET_EXEC         2
#define ET_DYN          3       /* can be loaded anywhere */
#define EM_386          3

#define PT_NULL         0
#define PT_LOAD         1
#define PT_INTERP       3
#define PT_PHDR         6

#define PF_X            1
#define PF_W            2
#define PF_R            4

/* Auxiliary vector types */
#define AT_NULL         0
#define AT_PHDR         3
#define AT_PHENT        4
#define AT_PHNUM        5
#define AT_PAGESZ       6
#define AT_BASE         7       /* where the dynamic linker is */
#define AT_ENTRY        9
#define AT_UID          11
#define AT_EUID         12
#define AT_GID          13
#define AT_EGID         14
#define AT_SECURE       23      /* the program has more privileges than whoever started it */
#define AT_EXECFN       31      /* path of the program */

typedef struct {
    uint8_t  e_ident[EI_NIDENT];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint32_t e_entry;
    uint32_t e_phoff;
    uint32_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf32_Ehdr;

typedef struct {
    uint32_t p_type;
    uint32_t p_offset;
    uint32_t p_vaddr;
    uint32_t p_paddr;
    uint32_t p_filesz;
    uint32_t p_memsz;
    uint32_t p_flags;
    uint32_t p_align;
} Elf32_Phdr;

#endif
