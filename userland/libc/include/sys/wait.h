#ifndef _SYS_WAIT_H
#define _SYS_WAIT_H

#include <features.h>
#include <sys/types.h>
#include <butos/wait.h>
#include <signal.h>

__BEGIN_DECLS

#define WEXITSTATUS(s)  (((s) & 0xff00) >> 8)
#define WTERMSIG(s)     ((s) & 0x7f)
#define WSTOPSIG(s)     WEXITSTATUS(s)
#define WIFEXITED(s)    (!WTERMSIG(s))
#define WIFSTOPPED(s)   (((s) & 0xff) == 0x7f)
#define WIFSIGNALED(s)  (((s) & 0xffff) - 1U < 0xffu)
#define WIFCONTINUED(s) ((s) == 0xffff)
#define WCOREDUMP(s)    ((s) & 0x80)
#define W_EXITCODE(r, s) BUTOS_W_EXITCODE(r, s)
#define W_STOPCODE(s)   BUTOS_W_STOPCODE(s)
#define WEXITED         4
#define WSTOPPED        WUNTRACED
#define WNOWAIT         0x1000000

typedef enum { P_ALL = 0, P_PID = 1, P_PGID = 2 } idtype_t;

struct rusage;

pid_t   wait(int *);
pid_t   waitpid(pid_t, int *, int);
pid_t   wait3(int *, int, struct rusage *);
pid_t   wait4(pid_t, int *, int, struct rusage *);
int     waitid(idtype_t, id_t, siginfo_t *, int);

__END_DECLS

#endif
