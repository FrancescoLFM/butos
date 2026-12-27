#ifndef _SYS_REBOOT_H
#define _SYS_REBOOT_H

#include <features.h>
#include <butos/syscall.h>

__BEGIN_DECLS

#define RB_AUTOBOOT     BUTOS_RB_REBOOT
#define RB_POWER_OFF    BUTOS_RB_POWEROFF
#define RB_HALT_SYSTEM  BUTOS_RB_HALT

/* reboot(cmd) or, for BUTOS_RB_TEST_EXIT, reboot2(cmd, status) */
int reboot(int);
int butos_reboot(int, int);

__END_DECLS

#endif
