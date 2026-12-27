#ifndef _LANGINFO_H
#define _LANGINFO_H

#include <features.h>
#include <locale.h>

__BEGIN_DECLS

typedef int nl_item;

#define CODESET     0
#define RADIXCHAR   1
#define THOUSEP     2
#define YESEXPR     9
#define NOEXPR      10
#define CRNCYSTR    11
#define ERA         12
#define ERA_D_FMT   13
#define ERA_D_T_FMT 14
#define ERA_T_FMT   15
#define ALT_DIGITS  16

#define DAY_1       100
#define DAY_2       101
#define DAY_3       102
#define DAY_4       103
#define DAY_5       104
#define DAY_6       105
#define DAY_7       106
#define ABDAY_1     107
#define ABDAY_2     108
#define ABDAY_3     109
#define ABDAY_4     110
#define ABDAY_5     111
#define ABDAY_6     112
#define ABDAY_7     113
#define MON_1       114
#define MON_2       115
#define MON_3       116
#define MON_4       117
#define MON_5       118
#define MON_6       119
#define MON_7       120
#define MON_8       121
#define MON_9       122
#define MON_10      123
#define MON_11      124
#define MON_12      125
#define ABMON_1     126
#define ABMON_2     127
#define ABMON_3     128
#define ABMON_4     129
#define ABMON_5     130
#define ABMON_6     131
#define ABMON_7     132
#define ABMON_8     133
#define ABMON_9     134
#define ABMON_10    135
#define ABMON_11    136
#define ABMON_12    137
#define AM_STR      138
#define PM_STR      139
#define D_T_FMT     140
#define D_FMT       141
#define T_FMT       142
#define T_FMT_AMPM  143

char *nl_langinfo(nl_item);
char *nl_langinfo_l(nl_item, locale_t);

__END_DECLS

#endif
