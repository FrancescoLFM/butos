/* Helpers of the shell tests (on top of tests/lib/prog.h) */
#ifndef SHT_H
#define SHT_H

#include "prog.h"

#ifndef SH_PATH
#define SH_PATH "/bin/sh"
#endif

/* Runs `sh -c script`, expects stdout and exit status */
#define SH(expected, script) EXPECT_OUT(expected, 0, NULL, SH_PATH, "-c", script)
#define SHS(expected, status, script) EXPECT_OUT(expected, status, NULL, SH_PATH, "-c", script)
/* With stdin */
#define SHI(expected, input, script) EXPECT_OUT(expected, 0, input, SH_PATH, "-c", script)

#endif
