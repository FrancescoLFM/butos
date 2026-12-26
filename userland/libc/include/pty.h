#ifndef _PTY_H
#define _PTY_H

#include <features.h>
#include <sys/types.h>
#include <termios.h>

__BEGIN_DECLS

/* Pseudo terminals; the arguments after the descriptors may be NULL */
int     openpty(int *, int *, char *, const struct termios *, const struct winsize *);
int     login_tty(int);
pid_t   forkpty(int *, char *, const struct termios *, const struct winsize *);

__END_DECLS

#endif
