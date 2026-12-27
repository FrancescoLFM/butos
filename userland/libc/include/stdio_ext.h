#ifndef _STDIO_EXT_H
#define _STDIO_EXT_H

#include <stdio.h>

size_t  __fbufsize(FILE *);
size_t  __fpending(FILE *);
int     __freading(FILE *);
int     __fwriting(FILE *);
int     __freadable(FILE *);
int     __fwritable(FILE *);
int     __flbf(FILE *);
void    __fpurge(FILE *);
int     fpurge(FILE *);

void __fseterr(FILE *);
/* What is already read and waits in the buffer (gnulib) */
size_t __freadahead(FILE *);
const char *__freadptr(FILE *, size_t *);
void __freadptrinc(FILE *, size_t);

#endif
