#ifndef _BUTOS_WAIT_H
#define _BUTOS_WAIT_H

#define WNOHANG     1
#define WUNTRACED   2
#define WCONTINUED  8

/*
 * Status encoding (as on Linux):
 *   exited:     (code & 0xff) << 8
 *   killed:     sig (| 0x80 if it dumped core)
 *   stopped:    (sig << 8) | 0x7f
 *   continued:  0xffff
 */
#define BUTOS_W_EXITCODE(code, sig)  (((code) << 8) | (sig))
#define BUTOS_W_STOPCODE(sig)        (((sig) << 8) | 0x7f)

#endif
