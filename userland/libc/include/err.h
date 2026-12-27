#ifndef _ERR_H
#define _ERR_H

#include <features.h>
#include <stdarg.h>

__BEGIN_DECLS

void warn(const char *, ...) __b_printflike(1, 2);
void vwarn(const char *, va_list) __b_printflike(1, 0);
void warnx(const char *, ...) __b_printflike(1, 2);
void vwarnx(const char *, va_list) __b_printflike(1, 0);
__b_noreturn void err(int, const char *, ...) __b_printflike(2, 3);
__b_noreturn void verr(int, const char *, va_list) __b_printflike(2, 0);
__b_noreturn void errx(int, const char *, ...) __b_printflike(2, 3);
__b_noreturn void verrx(int, const char *, va_list) __b_printflike(2, 0);

__END_DECLS

#endif
