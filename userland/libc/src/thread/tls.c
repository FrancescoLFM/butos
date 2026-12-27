/* Thread local storage, locks, errno */

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "../internal/ldso.h"
#include "../internal/lock.h"
#include "../internal/pthread_impl.h"
#include <butos/syscall_raw.h>

/* Modules with a place before the __pthread, the room they take (aligned) and its alignment */
static struct __tls_module *modules;
static size_t tls_len, tls_align = 16;
static unsigned late_modules;

/* Enough for the main thread of most programs */
static char builtin[sizeof(struct __pthread) + 256];

int __libc_threaded;
const Elf32_Phdr *__program_phdr;
int __program_phnum;

size_t __tls_size(void)
{
    return tls_len + sizeof(struct __pthread) + tls_align;
}

struct __pthread *__tls_place(char *mem)
{
    unsigned long at = ((unsigned long) mem + tls_len + tls_align - 1) & ~(unsigned long) (tls_align - 1);
    struct __pthread *t = (struct __pthread *) at;

    for (struct __tls_module *m = modules; m; m = m->next)
        memcpy((char *) t - m->offset, m->image, m->len);
    t->self = t;
    return t;
}

/* The program is the first: the linker takes for granted that it comes right before the
   __pthread */
void __tls_add(struct __tls_module *m)
{
    struct __tls_module **end = &modules;

    if (m->size == 0)
        return;
    if (m->align == 0)
        m->align = 1;
    if (m->align > tls_align)
        tls_align = m->align;
    tls_len = m->offset = (tls_len + m->size + m->align - 1) & ~(m->align - 1);
    while (*end)
        end = &(*end)->next;
    *end = m;
}

void __tls_add_late(struct __tls_module *m)
{
    if (m->size)
        m->id = late_modules++;
}

/* The __pthread of the main thread, with the variables that are known */
static struct __pthread *place_main(void)
{
    static int used;
    char *mem = builtin;

    if (__tls_size() > sizeof builtin || used) {
        long r = __syscall6(SYS_mmap, 0, (long) __tls_size(), PROT_READ | PROT_WRITE,
                            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

        if ((unsigned long) r > -4096UL)
            __syscall1(SYS_exit, 127);
        mem = (char *) r;
    }
    used = 1;
    return __tls_place(mem);
}

void __tls_ready(void)
{
    struct __pthread *t, *old = __self();

    if (tls_len == 0)
        return;
    t = place_main();
    t->tid = old->tid;
    t->err = old->err;
    __syscall1(SYS_set_tls, (long) t);
}

void __init_tls(const unsigned long *auxv)
{
    static struct __tls_module program;
    struct __pthread *t;

    for (; auxv[0] != AT_NULL; auxv += 2)
        if (auxv[0] == AT_PHDR)
            __program_phdr = (const Elf32_Phdr *) auxv[1];
        else if (auxv[0] == AT_PHNUM)
            __program_phnum = (int) auxv[1];
#ifndef SHARED
    for (int i = 0; __program_phdr && i < __program_phnum; i++) {
        const Elf32_Phdr *ph = &__program_phdr[i];

        if (ph->p_type != PT_TLS)
            continue;
        program.image = (const void *) ph->p_vaddr;
        program.len = ph->p_filesz;
        program.size = ph->p_memsz;
        program.align = ph->p_align;
        __tls_add(&program);
    }
#else
    (void) program;
#endif
    t = place_main();
    __syscall1(SYS_set_tls, (long) t);
    t->tid = (int) __syscall0(SYS_gettid);
}

/* The variables of a module for this thread, from the beginning of the module */
static char *late_block(struct __tls_module *m)
{
    struct __pthread *t = __self();
    size_t align = m->align < 16 ? 16 : m->align;
    void *p;

    if (m->id >= t->dtv_len) {
        unsigned len = late_modules;
        void **dtv = realloc(t->dtv, len * sizeof *dtv);

        if (!dtv)
            abort();
        memset(dtv + t->dtv_len, 0, (len - t->dtv_len) * sizeof *dtv);
        t->dtv = dtv;
        t->dtv_len = len;
    }
    p = t->dtv[m->id];
    if (!p) {
        if (posix_memalign(&p, align, m->size))
            abort();
        memcpy(p, m->image, m->len);
        memset((char *) p + m->len, 0, m->size - m->len);
        t->dtv[m->id] = p;
    }
    return p;
}

void *__tls_get_addr(struct __tls_index *at)
{
    if (at->module->offset)
        return (char *) __self() - at->module->offset + at->offset;
    return late_block(at->module) + at->offset;
}

/* The one that gcc calls on i386: the argument is in %eax */
void *___tls_get_addr(struct __tls_index *at) __attribute__((regparm(1)));
void *___tls_get_addr(struct __tls_index *at)
{
    return __tls_get_addr(at);
}

void __tls_free(struct __pthread *t)
{
    for (unsigned i = 0; i < t->dtv_len; i++)
        free(t->dtv[i]);
    free(t->dtv);
    free(t->dl_message);
    t->dtv = NULL;
    t->dtv_len = 0;
    t->dl_message = NULL;
}

int *__errno_location(void)
{
    return &__self()->err;
}

int __futex_wait(volatile int *addr, int val, const struct timespec *deadline, clockid_t clock)
{
    return (int) -__syscall5(SYS_futex, (long) addr, FUTEX_WAIT, val, (long) deadline, clock);
}

void __futex_wake(volatile int *addr, int count)
{
    __syscall3(SYS_futex, (long) addr, FUTEX_WAKE, count);
}

/* 0: free, 1: taken, 2: taken and somebody may be waiting */
void __lock(volatile int *l)
{
    int seen = __sync_val_compare_and_swap(l, 0, 1);

    while (seen != 0) {
        if (seen == 2 || __sync_val_compare_and_swap(l, 1, 2) != 0)
            __futex_wait(l, 2, NULL, CLOCK_REALTIME);
        seen = __sync_val_compare_and_swap(l, 0, 2);
    }
}

void __unlock(volatile int *l)
{
    if (__sync_fetch_and_sub(l, 1) != 1) {
        *l = 0;
        __futex_wake(l, 1);
    }
}
