#ifndef _LIBINTL_H
#define _LIBINTL_H

/* Message catalogs (.mo files, in UTF-8), by default in /usr/share/locale */

#include <features.h>

#define __USE_GNU_GETTEXT 1

__BEGIN_DECLS

char *gettext(const char *);
char *dgettext(const char *, const char *);
char *dcgettext(const char *, const char *, int);
char *ngettext(const char *, const char *, unsigned long);
char *dngettext(const char *, const char *, const char *, unsigned long);
char *dcngettext(const char *, const char *, const char *, unsigned long, int);
char *textdomain(const char *);
char *bindtextdomain(const char *, const char *);
char *bind_textdomain_codeset(const char *, const char *);

__END_DECLS

#endif
