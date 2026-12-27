#ifndef _SHADOW_H
#define _SHADOW_H

#include <features.h>
#include <stddef.h>
#include <stdio.h>

#define SHADOW "/etc/shadow"

__BEGIN_DECLS

/* Dates are in days since 1970; -1 (an empty field): not set */
struct spwd {
    char   *sp_namp;
    char   *sp_pwdp;
    long    sp_lstchg;
    long    sp_min;
    long    sp_max;
    long    sp_warn;
    long    sp_inact;
    long    sp_expire;
    unsigned long sp_flag;
};

struct spwd *getspnam(const char *);
int     getspnam_r(const char *, struct spwd *, char *, size_t, struct spwd **);
struct spwd *getspent(void);
void    setspent(void);
void    endspent(void);
struct spwd *fgetspent(FILE *);
struct spwd *sgetspent(const char *);
int     putspent(const struct spwd *, FILE *);

/* Exclusive right to modify the user database, waits up to 15 seconds */
int     lckpwdf(void);
int     ulckpwdf(void);

__END_DECLS

#endif
