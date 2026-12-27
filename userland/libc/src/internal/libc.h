#ifndef _LIBC_INTERNAL_H
#define _LIBC_INTERNAL_H

/* Declarations shared by the libc sources, never installed */

#include <stddef.h>
#include <sys/types.h>

#define __hidden __attribute__((__visibility__("hidden")))

extern char **environ;
extern char *__progname;
extern size_t __libc_pagesize;
/* The program has more privileges than whoever started it */
extern int __libc_secure;

/* stdio: flush every open stream (exit, abort) */
void __stdio_exit(void);

/* fp/: exact binary <-> decimal conversion used by printf and strtod */
struct __fpparts {
    unsigned long long mant;    /* value = mant * 2^exp */
    int exp;
    int neg;
    int cls;                    /* FP_ZERO, FP_NAN, ... from <math.h> */
};

void __fp_decompose_ld(long double, struct __fpparts *);
long double __fp_compose_ld(unsigned long long, int, int);
double __fp_compose_d(unsigned long long, int, int);
float __fp_compose_f(unsigned long long, int, int);

/*
 * Parses a floating point number (decimal, hex, inf, nan) and rounds it to
 * `bits` of precision with the minimum binary exponent `emin` (the exponent
 * of the smallest denormal). Returns 0 if no number was found.
 */
int __fp_parse(const char *s, char **end, int bits, int emin, int emax,
               unsigned long long *mant, int *exp, int *neg, int *cls);

/* Shared by the exec family and posix_spawn */
int __execvpe(const char *file, char *const argv[], char *const envp[]);

/* locale/: what setlocale(category, NULL) returns */
const char *__locale_name(int category);

/* time/: civil conversions */
struct tm;
long long __tm_to_secs(const struct tm *);
int __secs_to_tm(long long, struct tm *);

#endif
