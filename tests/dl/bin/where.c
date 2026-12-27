/* Says from where libone.so.1 comes, and what is left of LD_LIBRARY_PATH */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include "dl.h"

int main(void)
{
    Dl_info info;

    if (one_weak() || !dladdr(dlsym(RTLD_DEFAULT, "one_weak"), &info))
        return 1;
    printf("%s %s\n", info.dli_fname, getenv("LD_LIBRARY_PATH") ? "set" : "unset");
    return 0;
}
