#ifndef _WCHAR_H
#define _WCHAR_H

#include <features.h>
#include <stddef.h>
#include <stdarg.h>

__BEGIN_DECLS

#ifndef _BUTOS_WINT_T
#define _BUTOS_WINT_T
#ifdef __WINT_TYPE__
typedef __WINT_TYPE__ wint_t;
#else
typedef unsigned int wint_t;
#endif
#endif

typedef struct {
    unsigned int __count;   /* continuation bytes still expected */
    unsigned int __wc;      /* partial character */
} mbstate_t;

#ifndef WEOF
#define WEOF ((wint_t) -1)
#endif
#ifndef WCHAR_MIN
#define WCHAR_MIN (-2147483647-1)
#define WCHAR_MAX 2147483647
#endif

struct tm;
typedef struct __butos_file __wchar_FILE;

size_t  wcslen(const wchar_t *);
size_t  wcsnlen(const wchar_t *, size_t);
wchar_t *wcscpy(wchar_t *__b_restrict, const wchar_t *__b_restrict);
wchar_t *wcsncpy(wchar_t *__b_restrict, const wchar_t *__b_restrict, size_t);
wchar_t *wcscat(wchar_t *__b_restrict, const wchar_t *__b_restrict);
wchar_t *wcsncat(wchar_t *__b_restrict, const wchar_t *__b_restrict, size_t);
int     wcscmp(const wchar_t *, const wchar_t *);
int     wcsncmp(const wchar_t *, const wchar_t *, size_t);
int     wcscoll(const wchar_t *, const wchar_t *);
int     wcscasecmp(const wchar_t *, const wchar_t *);
wchar_t *wcschr(const wchar_t *, wchar_t);
wchar_t *wcsrchr(const wchar_t *, wchar_t);
wchar_t *wcsstr(const wchar_t *__b_restrict, const wchar_t *__b_restrict);
size_t  wcsspn(const wchar_t *, const wchar_t *);
size_t  wcscspn(const wchar_t *, const wchar_t *);
wchar_t *wcspbrk(const wchar_t *, const wchar_t *);
wchar_t *wcstok(wchar_t *__b_restrict, const wchar_t *__b_restrict, wchar_t **__b_restrict);
wchar_t *wcsdup(const wchar_t *);
wchar_t *wmemcpy(wchar_t *__b_restrict, const wchar_t *__b_restrict, size_t);
wchar_t *wmemmove(wchar_t *, const wchar_t *, size_t);
wchar_t *wmemset(wchar_t *, wchar_t, size_t);
wchar_t *wmemchr(const wchar_t *, wchar_t, size_t);
int     wmemcmp(const wchar_t *, const wchar_t *, size_t);
long    wcstol(const wchar_t *__b_restrict, wchar_t **__b_restrict, int);
unsigned long wcstoul(const wchar_t *__b_restrict, wchar_t **__b_restrict, int);
double  wcstod(const wchar_t *__b_restrict, wchar_t **__b_restrict);

wint_t  btowc(int);
int     wctob(wint_t);
int     mbsinit(const mbstate_t *);
size_t  mbrlen(const char *__b_restrict, size_t, mbstate_t *__b_restrict);
size_t  mbrtowc(wchar_t *__b_restrict, const char *__b_restrict, size_t, mbstate_t *__b_restrict);
size_t  wcrtomb(char *__b_restrict, wchar_t, mbstate_t *__b_restrict);
size_t  mbsrtowcs(wchar_t *__b_restrict, const char **__b_restrict, size_t, mbstate_t *__b_restrict);
size_t  wcsrtombs(char *__b_restrict, const wchar_t **__b_restrict, size_t, mbstate_t *__b_restrict);
size_t  mbsnrtowcs(wchar_t *__b_restrict, const char **__b_restrict, size_t, size_t, mbstate_t *__b_restrict);
size_t  wcsnrtombs(char *__b_restrict, const wchar_t **__b_restrict, size_t, size_t, mbstate_t *__b_restrict);
int     wcwidth(wchar_t);
int     wcswidth(const wchar_t *, size_t);

wint_t  fgetwc(__wchar_FILE *);
wint_t  getwc(__wchar_FILE *);
wint_t  getwchar(void);
wint_t  fputwc(wchar_t, __wchar_FILE *);
wint_t  putwc(wchar_t, __wchar_FILE *);
wint_t  putwchar(wchar_t);
int     fputws(const wchar_t *__b_restrict, __wchar_FILE *__b_restrict);
wint_t  ungetwc(wint_t, __wchar_FILE *);
int     fwide(__wchar_FILE *, int);
int     swprintf(wchar_t *__b_restrict, size_t, const wchar_t *__b_restrict, ...);
size_t  wcsftime(wchar_t *__b_restrict, size_t, const wchar_t *__b_restrict, const struct tm *__b_restrict);

__END_DECLS

#include <wctype.h>

#endif
