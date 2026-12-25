#ifndef _LIBINTL_H
#define _LIBINTL_H

/* No message catalogs: identity translations */
#define gettext(s)              ((char *) (s))
#define dgettext(d, s)          ((char *) (s))
#define dcgettext(d, s, c)      ((char *) (s))
#define ngettext(s, p, n)       ((char *) ((n) == 1 ? (s) : (p)))
#define textdomain(d)           ((char *) "messages")
#define bindtextdomain(d, dir)  ((char *) (dir))

#endif
