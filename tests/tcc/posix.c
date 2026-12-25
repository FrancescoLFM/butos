/* a tcc-compiled program using fork, exec, pipes, wait and signals */
#include "tt.h"

int main(void)
{
    BUILD("-o", "/tmp/posix", "data/posix.c");
    RUN("read 'through the pipe', child exit 3\n"
        "child says hi\n"
        "exec child exit 7\n"
        "signal caught\n"
        "killed by 15\n", 0, "/tmp/posix");
    unlink("/tmp/posix");
    return prog_done("posix");
}
