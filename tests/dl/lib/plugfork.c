/* Its constructor calls fork: both processes come back from the dlopen */
#include <sys/types.h>
#include <unistd.h>

pid_t fork_result = -1;

static __attribute__((constructor)) void start(void)
{
    fork_result = fork();
}
