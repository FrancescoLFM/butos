#ifndef _CTYPE_H
#define _CTYPE_H

#include <features.h>

__BEGIN_DECLS

int isalnum(int);
int isalpha(int);
int isascii(int);
int isblank(int);
int iscntrl(int);
int isdigit(int);
int isgraph(int);
int islower(int);
int isprint(int);
int ispunct(int);
int isspace(int);
int isupper(int);
int isxdigit(int);
int tolower(int);
int toupper(int);
int toascii(int);

__END_DECLS

#define _tolower(c) tolower(c)
#define _toupper(c) toupper(c)

#endif
