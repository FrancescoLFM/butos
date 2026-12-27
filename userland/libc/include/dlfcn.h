#ifndef _DLFCN_H
#define _DLFCN_H

#include <features.h>

/* Libraries loaded while the program runs (doc/libc.md). Only for dynamic programs */

#define RTLD_LAZY       1       /* accepted, but everything is bound at once */
#define RTLD_NOW        2
#define RTLD_NOLOAD     4
#define RTLD_GLOBAL     0x100
#define RTLD_LOCAL      0
#define RTLD_NODELETE   0x1000  /* always: a library is never unloaded */

#define RTLD_DEFAULT    ((void *) 0)
#define RTLD_NEXT       ((void *) -1L)

typedef struct {
    const char *dli_fname;
    void *dli_fbase;
    const char *dli_sname;
    void *dli_saddr;
} Dl_info;

__BEGIN_DECLS

void *dlopen(const char *, int);
void *dlsym(void *__b_restrict, const char *__b_restrict);
int dlclose(void *);
char *dlerror(void);
int dladdr(const void *, Dl_info *);

__END_DECLS

#endif
