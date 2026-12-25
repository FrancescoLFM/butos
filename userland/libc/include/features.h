#ifndef _FEATURES_H
#define _FEATURES_H

/*
 * Butos libc feature macros. Everything (C99, POSIX.1-2008, XSI and the
 * common BSD/GNU extensions) is always exposed: the _*_SOURCE macros are
 * accepted and ignored.
 */

#define __BUTOS_LIBC__  1
#define _POSIX_VERSION  200809L
#define _POSIX2_VERSION 200809L
#define _XOPEN_VERSION  700

/* Attributes only for compilers that are really GCC compatible (not tcc) */
#if defined(__GNUC__) && !defined(__TINYC__)
#define __b_noreturn        __attribute__((__noreturn__))
#define __b_printflike(a,b) __attribute__((__format__(__printf__, a, b)))
#define __b_scanflike(a,b)  __attribute__((__format__(__scanf__, a, b)))
#define __b_malloc          __attribute__((__malloc__))
#define __b_returns_twice   __attribute__((__returns_twice__))
#else
#define __b_noreturn
#define __b_printflike(a,b)
#define __b_scanflike(a,b)
#define __b_malloc
#define __b_returns_twice
#endif

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 199901L
#define __b_restrict restrict
#else
#define __b_restrict
#endif

#ifdef __cplusplus
#define __BEGIN_DECLS extern "C" {
#define __END_DECLS   }
#else
#define __BEGIN_DECLS
#define __END_DECLS
#endif

#endif
