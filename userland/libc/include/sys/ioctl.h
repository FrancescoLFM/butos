#ifndef _SYS_IOCTL_H
#define _SYS_IOCTL_H

#include <features.h>
#include <butos/ioctl.h>
#include <butos/termios.h>

__BEGIN_DECLS

int ioctl(int, int, ...);

__END_DECLS

#endif
