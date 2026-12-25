#ifndef _WCTYPE_H
#define _WCTYPE_H

#include <features.h>
#include <stddef.h>

__BEGIN_DECLS

#ifndef __B_WINT_DEFINED
#define __B_WINT_DEFINED
#endif
#ifdef __WINT_TYPE__
typedef __WINT_TYPE__ __b_wint_t;
#else
typedef unsigned int __b_wint_t;
#endif

typedef unsigned long wctype_t;
typedef const int *wctrans_t;

#ifndef WEOF
#define WEOF ((__b_wint_t) -1)
#endif

int     iswalnum(__b_wint_t);
int     iswalpha(__b_wint_t);
int     iswblank(__b_wint_t);
int     iswcntrl(__b_wint_t);
int     iswdigit(__b_wint_t);
int     iswgraph(__b_wint_t);
int     iswlower(__b_wint_t);
int     iswprint(__b_wint_t);
int     iswpunct(__b_wint_t);
int     iswspace(__b_wint_t);
int     iswupper(__b_wint_t);
int     iswxdigit(__b_wint_t);
int     iswctype(__b_wint_t, wctype_t);
wctype_t wctype(const char *);
__b_wint_t towlower(__b_wint_t);
__b_wint_t towupper(__b_wint_t);
__b_wint_t towctrans(__b_wint_t, wctrans_t);
wctrans_t wctrans(const char *);

__END_DECLS

#endif
