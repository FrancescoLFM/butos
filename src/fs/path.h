#ifndef PATH_H
#define PATH_H

#include <include/def.h>

/* Longest path (with the terminator) the kernel accepts, and longest name */
#define PATH_MAX        4096
#define NAME_MAX        255

/*
    Turns path, absolute or relative to cwd (absolute), into a normalized absolute path:
    "." and empty components are dropped, ".." removes the previous one (stopping at /),
    no trailing slash except for the root. Fails on an empty path or if out is too small.
    Purely lexical (no lookups): path walks go through namei (fs/namei.c).
*/
int path_resolve(const char *cwd, const char *path, char *out, size_t size);

#endif
