#ifndef _REGEX_H
#define _REGEX_H

#include <features.h>
#include <stddef.h>
#include <sys/types.h>

__BEGIN_DECLS

typedef off_t regoff_t;

typedef struct {
    size_t  re_nsub;
    void   *__prog;
    int     __cflags;
} regex_t;

typedef struct {
    regoff_t rm_so;
    regoff_t rm_eo;
} regmatch_t;

/* regcomp flags */
#define REG_EXTENDED    1
#define REG_ICASE       2
#define REG_NEWLINE     4
#define REG_NOSUB       8

/* regexec flags */
#define REG_NOTBOL      1
#define REG_NOTEOL      2
#define REG_STARTEND    4

/* errors */
#define REG_OK          0
#define REG_NOMATCH     1
#define REG_BADPAT      2
#define REG_ECOLLATE    3
#define REG_ECTYPE      4
#define REG_EESCAPE     5
#define REG_ESUBREG     6
#define REG_EBRACK      7
#define REG_EPAREN      8
#define REG_EBRACE      9
#define REG_BADBR       10
#define REG_ERANGE      11
#define REG_ESPACE      12
#define REG_BADRPT      13
#define REG_ENOSYS      (-1)

int     regcomp(regex_t *__b_restrict, const char *__b_restrict, int);
int     regexec(const regex_t *__b_restrict, const char *__b_restrict, size_t,
                regmatch_t *__b_restrict, int);
size_t  regerror(int, const regex_t *__b_restrict, char *__b_restrict, size_t);
void    regfree(regex_t *);

__END_DECLS

#endif
