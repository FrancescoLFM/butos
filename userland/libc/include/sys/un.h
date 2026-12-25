#ifndef _SYS_UN_H
#define _SYS_UN_H

#include <features.h>
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>

/* Length of an address holding a file name */
#define SUN_LEN(su) (offsetof(struct sockaddr_un, sun_path) + strlen((su)->sun_path))

#endif
