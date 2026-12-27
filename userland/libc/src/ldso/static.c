/* <dlfcn.h> of static programs: there is no dynamic linker in them */
#ifndef SHARED

#include <dlfcn.h>
#include <link.h>
#include "../internal/ldso.h"

void __dl_lock(void)
{
}

void __dl_unlock(void)
{
}

static int failed;

void *dlopen(const char *name, int mode)
{
    (void) name;
    (void) mode;
    failed = 1;
    return NULL;
}

void *dlsym(void *restrict handle, const char *restrict name)
{
    (void) handle;
    (void) name;
    failed = 1;
    return NULL;
}

int dlclose(void *handle)
{
    (void) handle;
    return 0;
}

char *dlerror(void)
{
    char *msg = failed ? "not in a static program" : NULL;

    failed = 0;
    return msg;
}

int dladdr(const void *addr, Dl_info *info)
{
    (void) addr;
    (void) info;
    return 0;
}

int dl_iterate_phdr(int (*fn)(struct dl_phdr_info *, size_t, void *), void *data)
{
    struct dl_phdr_info info = { 0 };

    info.dlpi_name = "";
    info.dlpi_phdr = __program_phdr;
    info.dlpi_phnum = (Elf32_Half) __program_phnum;
    return fn(&info, sizeof info, data);
}

#endif
