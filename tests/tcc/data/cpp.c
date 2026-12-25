/* preprocessor: -D, -U, -I, predefined macros */
#include <defs.h>
#define STR(x) #x
#define XSTR(x) STR(x)
#define CAT(a, b) a##b
#define VA(fmt, ...) fmt, __VA_ARGS__
line: __LINE__
value: VALUE
cat: CAT(foo, bar)
str: XSTR(VALUE)
va: VA("%d %d", 1, 2)
#ifdef REMOVED
removed is defined
#else
removed is not defined
#endif
#if defined(__butos__) && defined(__unix__) && defined(__i386__) && defined(__ELF__)
platform: butos
#endif
#ifdef __linux__
linux
#endif
#if __STDC_VERSION__ >= 199901L && defined(__TINYC__)
c99 tinycc
#endif
from header: DEFS_H
