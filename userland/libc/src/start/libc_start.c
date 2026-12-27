#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../internal/ldso.h"
#include "../internal/libc.h"
#include "../internal/pthread_impl.h"

char **environ;
char *__progname = "";
char *program_invocation_name = "";
char *program_invocation_short_name = "";
size_t __libc_pagesize = 4096;
int __libc_secure;

typedef void (*__fn_t)(void);

#ifndef SHARED
/* Provided by the linker script (or by tcc's linker); weak so a missing array is empty */
extern __fn_t __preinit_array_start[] __attribute__((weak, visibility("hidden")));
extern __fn_t __preinit_array_end[] __attribute__((weak, visibility("hidden")));
extern __fn_t __init_array_start[] __attribute__((weak, visibility("hidden")));
extern __fn_t __init_array_end[] __attribute__((weak, visibility("hidden")));
extern __fn_t __fini_array_start[] __attribute__((weak, visibility("hidden")));
extern __fn_t __fini_array_end[] __attribute__((weak, visibility("hidden")));
extern void _init(void) __attribute__((weak));
extern void _fini(void) __attribute__((weak));

static void run_constructors(void)
{
    __fn_t *f;

    if (__preinit_array_start && __preinit_array_end)
        for (f = __preinit_array_start; f < __preinit_array_end; f++)
            (*f)();
    if (_init)
        _init();
    if (__init_array_start && __init_array_end)
        for (f = __init_array_start; f < __init_array_end; f++)
            (*f)();
}
#endif

void __libc_fini(void);
void __libc_start(int (*main)(int, char **, char **), long *sp);

void __libc_fini(void)
{
#ifdef SHARED
    __dl_end_program();
#else
    __fn_t *f;

    if (__fini_array_start && __fini_array_end)
        for (f = __fini_array_end; f > __fini_array_start; )
            (*--f)();
    if (_fini)
        _fini();
#endif
}

/* A set-id program started with its standard descriptors closed would write
   its messages into the first files it opens */
static void open_std(void)
{
    int fd;

    do
        fd = open("/dev/null", O_RDWR);
    while (fd >= 0 && fd < 2);
    if (fd > 2)
        close(fd);
}

void __libc_start(int (*main)(int, char **, char **), long *sp)
{
    int argc = (int) sp[0];
    char **argv = (char **) (sp + 1);
    char **envp = argv + argc + 1;
    char **p;
    unsigned long *aux;

    environ = envp;
    for (p = envp; *p; p++)
        ;
#ifndef SHARED
    __init_tls((unsigned long *) (p + 1));
#endif
    for (aux = (unsigned long *) (p + 1); aux[0] != AT_NULL; aux += 2)
        if (aux[0] == AT_PAGESZ && aux[1])
            __libc_pagesize = aux[1];
        else if (aux[0] == AT_SECURE)
            __libc_secure = (int) aux[1];
    if (__libc_secure)
        open_std();

    if (argc > 0 && argv[0]) {
        char *slash = strrchr(argv[0], '/');
        program_invocation_name = argv[0];
        __progname = program_invocation_short_name = slash ? slash + 1 : argv[0];
    }

#ifdef SHARED
    __dl_start_program();
#else
    run_constructors();
#endif

    exit(main(argc, argv, envp));
}
