#ifndef _LINK_H
#define _LINK_H

#include <dlfcn.h>
#include <elf.h>
#include <features.h>
#include <stddef.h>

#define ElfW(type)      Elf32_##type

__BEGIN_DECLS

struct dl_phdr_info {
    ElfW(Addr) dlpi_addr;           /* added to the addresses of the file */
    const char *dlpi_name;          /* "" for the program */
    const ElfW(Phdr) *dlpi_phdr;
    ElfW(Half) dlpi_phnum;
    unsigned long long dlpi_adds;   /* objects loaded since the start */
    unsigned long long dlpi_subs;
    size_t dlpi_tls_modid;
    void *dlpi_tls_data;
};

/* Calls the function for the program and for each library, until it returns nonzero */
int dl_iterate_phdr(int (*)(struct dl_phdr_info *, size_t, void *), void *);

__END_DECLS

#endif
