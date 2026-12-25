#ifndef _LIBC_FP_H
#define _LIBC_FP_H

/*
 * Exact decimal expansion of mant * 2^e2: stores the significant digits
 * (ASCII, NUL terminated, no leading/trailing zeros) in *digits, so that the
 * value is 0.DIGITS * 10^dexp. Uses `small` when it is large enough,
 * otherwise a malloc'ed buffer the caller frees. Returns the digit count,
 * -1 on allocation failure.
 */
int __fp_digits(unsigned long long mant, int e2, char **digits, int *dexp, char *small, int smallcap);

#endif
