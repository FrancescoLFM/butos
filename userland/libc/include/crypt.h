#ifndef _CRYPT_H
#define _CRYPT_H

#include <features.h>

__BEGIN_DECLS

/* SHA-256 ("$5$salt$") and SHA-512 ("$6$salt$") hashes, with an optional
   "rounds=N$" before the salt. For any other setting the result is "*0" (or
   "*1"), which is never a valid hash. The result is overwritten by the next call */
char   *crypt(const char *, const char *);

__END_DECLS

#endif
