#ifndef PROC_EXEC_H
#define PROC_EXEC_H

#include <proc/proc.h>

/* Limits of the argument and environment strings passed to execve */
#define EXEC_ARG_MAX        (128 * 1024)
#define EXEC_ARGC_MAX       4096

/*
 * Replaces the image of p with the program at path (relative to p's cwd):
 * a static ET_EXEC i386 ELF, or a "#!interpreter [arg]" script. argv and
 * envp are NULL-terminated arrays of kernel strings. On success p->tf is set
 * to enter the program with the System V initial stack; on failure p is
 * untouched. Returns 0 or -errno.
 */
int exec_kernel(struct process *p, const char *path, char *const argv[], char *const envp[]);

/* execve(2): copies path, argv and envp from user memory and execs the current process */
long exec_user(const char *upath, char *const *uargv, char *const *uenvp);

#endif
