#ifndef _STDLIB_H
#define _STDLIB_H

#include <features.h>
#include <stddef.h>

__BEGIN_DECLS

#define EXIT_SUCCESS    0
#define EXIT_FAILURE    1
#define RAND_MAX        0x7fffffff
#define MB_CUR_MAX      ((size_t) 4)

typedef struct { int quot, rem; } div_t;
typedef struct { long quot, rem; } ldiv_t;
typedef struct { long long quot, rem; } lldiv_t;

int         atoi(const char *);
long        atol(const char *);
long long   atoll(const char *);
double      atof(const char *);
long        strtol(const char *__b_restrict, char **__b_restrict, int);
unsigned long strtoul(const char *__b_restrict, char **__b_restrict, int);
long long   strtoll(const char *__b_restrict, char **__b_restrict, int);
unsigned long long strtoull(const char *__b_restrict, char **__b_restrict, int);
double      strtod(const char *__b_restrict, char **__b_restrict);
float       strtof(const char *__b_restrict, char **__b_restrict);
long double strtold(const char *__b_restrict, char **__b_restrict);

void       *malloc(size_t) __b_malloc;
void       *calloc(size_t, size_t) __b_malloc;
void       *realloc(void *, size_t);
void       *reallocarray(void *, size_t, size_t);
void        free(void *);
int         posix_memalign(void **, size_t, size_t);
void       *aligned_alloc(size_t, size_t) __b_malloc;
void       *memalign(size_t, size_t) __b_malloc;
void       *valloc(size_t) __b_malloc;
size_t      malloc_usable_size(void *);

__b_noreturn void abort(void);
int         atexit(void (*)(void));
__b_noreturn void exit(int);
__b_noreturn void _Exit(int);
int         at_quick_exit(void (*)(void));
__b_noreturn void quick_exit(int);

char       *getenv(const char *);
char       *secure_getenv(const char *);
int         setenv(const char *, const char *, int);
int         unsetenv(const char *);
int         putenv(char *);
int         clearenv(void);
int         system(const char *);

void       *bsearch(const void *, const void *, size_t, size_t, int (*)(const void *, const void *));
void        qsort(void *, size_t, size_t, int (*)(const void *, const void *));
void        qsort_r(void *, size_t, size_t, int (*)(const void *, const void *, void *), void *);

int         abs(int);
long        labs(long);
long long   llabs(long long);
div_t       div(int, int);
ldiv_t      ldiv(long, long);
lldiv_t     lldiv(long long, long long);

int         rand(void);
int         rand_r(unsigned *);
void        srand(unsigned);
long        random(void);
void        srandom(unsigned);
char       *initstate(unsigned, char *, size_t);
char       *setstate(char *);
double      drand48(void);
double      erand48(unsigned short [3]);
long        lrand48(void);
long        nrand48(unsigned short [3]);
long        mrand48(void);
long        jrand48(unsigned short [3]);
void        srand48(long);
unsigned short *seed48(unsigned short [3]);
void        lcong48(unsigned short [7]);
unsigned    arc4random(void);
unsigned    arc4random_uniform(unsigned);
void        arc4random_buf(void *, size_t);

int         mblen(const char *, size_t);
int         mbtowc(__WCHAR_TYPE__ *__b_restrict, const char *__b_restrict, size_t);
int         wctomb(char *, __WCHAR_TYPE__);
size_t      mbstowcs(__WCHAR_TYPE__ *__b_restrict, const char *__b_restrict, size_t);
size_t      wcstombs(char *__b_restrict, const __WCHAR_TYPE__ *__b_restrict, size_t);

int         mkstemp(char *);
int         mkstemps(char *, int);
int         mkostemp(char *, int);
char       *mkdtemp(char *);
char       *mktemp(char *);
char       *realpath(const char *__b_restrict, char *__b_restrict);
int         getsubopt(char **, char *const *, char **);
int         posix_openpt(int);
int         grantpt(int);
int         unlockpt(int);
char       *ptsname(int);
int         ptsname_r(int, char *, size_t);
long        a64l(const char *);
char       *l64a(long);
char       *ecvt(double, int, int *__b_restrict, int *__b_restrict);
char       *fcvt(double, int, int *__b_restrict, int *__b_restrict);
char       *gcvt(double, int, char *);
int         getloadavg(double *, int);

__END_DECLS

#ifdef __GNUC__
#ifndef __TINYC__
#include <alloca.h>
#endif
#endif

#endif
