#ifndef LIBC_USERDB_H
#define LIBC_USERDB_H

#include <stdio.h>
#include <sys/types.h>

/* What the readers of /etc/passwd, /etc/group and /etc/shadow share. Damaged
   lines are skipped: an entry whose user id is missing must not become root */

/* Next line that fits in buf, without the newline; 0 at the end. The rest of a
   longer line must not be taken for a line */
int __userdb_line(FILE *f, char *buf, size_t size);
/* Splits at the colons: number of fields, up to max */
int __userdb_split(char *line, char **fields, int max);
/* A whole decimal number that isn't (uid_t) -1 */
int __userdb_id(const char *s, unsigned *id);

#endif
