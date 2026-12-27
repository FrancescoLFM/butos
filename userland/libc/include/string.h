#ifndef _STRING_H
#define _STRING_H

#include <features.h>
#include <stddef.h>

__BEGIN_DECLS

void   *memcpy(void *__b_restrict, const void *__b_restrict, size_t);
void   *memmove(void *, const void *, size_t);
void   *memset(void *, int, size_t);
int     memcmp(const void *, const void *, size_t);
void   *memchr(const void *, int, size_t);
void   *memrchr(const void *, int, size_t);
void   *memccpy(void *__b_restrict, const void *__b_restrict, int, size_t);
void   *mempcpy(void *__b_restrict, const void *__b_restrict, size_t);
void   *memmem(const void *, size_t, const void *, size_t);

char   *strcpy(char *__b_restrict, const char *__b_restrict);
char   *strncpy(char *__b_restrict, const char *__b_restrict, size_t);
char   *stpcpy(char *__b_restrict, const char *__b_restrict);
char   *stpncpy(char *__b_restrict, const char *__b_restrict, size_t);
char   *strcat(char *__b_restrict, const char *__b_restrict);
char   *strncat(char *__b_restrict, const char *__b_restrict, size_t);
size_t  strlcpy(char *__b_restrict, const char *__b_restrict, size_t);
size_t  strlcat(char *__b_restrict, const char *__b_restrict, size_t);
int     strcmp(const char *, const char *);
int     strncmp(const char *, const char *, size_t);
int     strcoll(const char *, const char *);
size_t  strxfrm(char *__b_restrict, const char *__b_restrict, size_t);
char   *strchr(const char *, int);
char   *strrchr(const char *, int);
char   *strchrnul(const char *, int);
size_t  strcspn(const char *, const char *);
size_t  strspn(const char *, const char *);
char   *strpbrk(const char *, const char *);
char   *strstr(const char *, const char *);
char   *strcasestr(const char *, const char *);
char   *strtok(char *__b_restrict, const char *__b_restrict);
char   *strtok_r(char *__b_restrict, const char *__b_restrict, char **__b_restrict);
char   *strsep(char **, const char *);
size_t  strlen(const char *);
size_t  strnlen(const char *, size_t);
char   *strdup(const char *) __b_malloc;
char   *strndup(const char *, size_t) __b_malloc;
char   *strerror(int);
int     strerror_r(int, char *, size_t);
char   *strsignal(int);

__END_DECLS

#include <strings.h>

#endif
