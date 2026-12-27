/* What the libraries of tests/dl/lib export */
#ifndef TESTS_DL_H
#define TESTS_DL_H

/* libtwo.so.1 */
extern char order[];                    /* a letter for each constructor, in order */
extern int two_shared;                  /* 2 at the start, copied into the programs that use it */
extern __thread int two_tls;            /* 22 at the start */
void note(char c);
int two_value(void);                    /* two_shared as the library sees it */
int *two_tls_addr(void);
int overridden(void);                   /* 2, unless the program has its own */

/* libone.so.1 */
extern __thread int one_tls;            /* 11 */
extern __thread char one_big[100];      /* zeros */
int one_calls(void);                    /* overridden() + two_value() */
int one_tls_next(void);                 /* ++one_tls */
typedef int (*fn_t)(void);
fn_t one_points_to_two(void);           /* &two_value */
extern const fn_t one_table[2];         /* { two_value, one_calls } */
int one_weak(void);                     /* whether nobody() exists */

#endif
