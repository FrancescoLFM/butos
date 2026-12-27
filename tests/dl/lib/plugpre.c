/* For LD_PRELOAD: takes the place of a function of libtwo.so.1 */
#include <dlfcn.h>
#include "dl.h"

int overridden(void)
{
    int (*next)(void) = (int (*)(void)) dlsym(RTLD_NEXT, "overridden");

    return next ? next() + 1000 : -1;
}
