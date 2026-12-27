#ifndef _ICONV_H
#define _ICONV_H

#include <features.h>
#include <stddef.h>

__BEGIN_DECLS

typedef void *iconv_t;

/* UTF-8, UTF-16, UTF-32 and UCS-2/4 (also LE and BE), ASCII, ISO-8859-1 and -15, CP1252, WCHAR_T */
iconv_t iconv_open(const char *, const char *);
size_t  iconv(iconv_t, char **__b_restrict, size_t *__b_restrict, char **__b_restrict, size_t *__b_restrict);
int     iconv_close(iconv_t);

__END_DECLS

#endif
