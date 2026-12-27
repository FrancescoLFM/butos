#ifndef _LIBC_PTHREAD_IMPL_H
#define _LIBC_PTHREAD_IMPL_H

#include <pthread.h>
#include <limits.h>
#include <time.h>
#include <butos/thread.h>

/*
 * What a thread knows about itself. %gs is a segment that starts at this
 * structure: %gs:0 is its address, and the thread local variables of the
 * program (PT_TLS) come right before it, at negative offsets, as the i386 ABI
 * wants. The libc itself has no __thread variables, because tcc can't link
 * them: what it needs for each thread is here.
 *
 * Before those of the program there are the variables of the libraries it was
 * linked with. Those of a library loaded by dlopen are somewhere else, allocated
 * when a thread first asks for them (__tls_get_addr), which is how libraries
 * reach their variables anyway.
 */
struct __tls_module {
    struct __tls_module *next;
    const void *image;                  /* initial contents, len bytes of size */
    size_t len, size, align;
    size_t offset;                      /* before the __pthread, 0: allocated by each thread */
    unsigned id;                        /* index in dtv, of the latter */
};

/* What the compiler passes to __tls_get_addr */
struct __tls_index {
    struct __tls_module *module;
    unsigned long offset;
};

struct __pthread {
    struct __pthread *self;             /* must be the first */
    volatile int tid;                   /* cleared by the kernel at the end */
    int err;                            /* errno */
    volatile int state;                 /* T_* */
    void *result;
    void *(*start)(void *);
    void *arg;
    char *map;                          /* mapping with guard, stack, TLS and this; NULL: not ours */
    size_t map_len;
    void *stack;
    size_t stack_size, guard_size;
    void **dtv;                         /* variables of the modules without an offset */
    unsigned dtv_len;
    char *dl_message;                   /* dlerror */
    int dl_failed;
    struct {
        unsigned generation;            /* of the key when it was set */
        void *value;
    } keys[PTHREAD_KEYS_MAX];
};

enum { T_JOINABLE, T_DETACHED, T_ENDED };

static inline struct __pthread *__self(void)
{
    struct __pthread *t;

    __asm__ ("movl %%gs:0, %0" : "=r"(t));
    return t;
}

/* Memory a thread needs above its stack, and its structure once that memory is zeroed */
size_t __tls_size(void);
struct __pthread *__tls_place(char *mem);
/* Main thread, from the auxiliary vector. Before it there isn't even errno */
void __init_tls(const unsigned long *auxv);
/* For the dynamic linker: another module at the start of the program, their variables for
   the main thread when they are all there, and a module of dlopen */
void __tls_add(struct __tls_module *);
void __tls_ready(void);
void __tls_add_late(struct __tls_module *);
/* A thread ends */
void __tls_free(struct __pthread *);
void *__tls_get_addr(struct __tls_index *);

void __pthread_forked(void);

/* Waits while *addr is val, until an absolute time (may be NULL): 0, or an errno number */
int __futex_wait(volatile int *addr, int val, const struct timespec *deadline, clockid_t clock);
void __futex_wake(volatile int *addr, int count);

#endif
