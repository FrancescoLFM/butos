#ifndef _LANGINFO_H
#define _LANGINFO_H

#include <features.h>

__BEGIN_DECLS

typedef int nl_item;

#define CODESET     0
#define RADIXCHAR   1
#define THOUSEP     2
#define D_T_FMT     3
#define D_FMT       4
#define T_FMT       5
#define T_FMT_AMPM  6
#define AM_STR      7
#define PM_STR      8
#define YESEXPR     9
#define NOEXPR      10
#define CRNCYSTR    11

char *nl_langinfo(nl_item);

__END_DECLS

#endif
