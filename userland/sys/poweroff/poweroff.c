/* poweroff - power off the system (see include/power.h) */
#include "power.h"

int main(int argc, char **argv)
{
    return power_main(argc, argv, PW_POWEROFF);
}
