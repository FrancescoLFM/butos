#ifndef DEFINE_H
#define DEFINE_H

#include <stdint.h>

#define IN
#define OUT

#define NULL    ((void*)(0))

#define EXIT_SUCCESS        0
#define EXIT_FAILURE        1

typedef unsigned long int size_t;
typedef long int ssize_t;
typedef long int off_t;
typedef int pid_t;
typedef unsigned int mode_t;
typedef unsigned int uid_t;
typedef unsigned int gid_t;

typedef unsigned long int   u32;
typedef unsigned short int  u16;
typedef unsigned char       u8;
typedef int8_t              i8;
typedef int16_t             i16;
typedef int32_t             i32;


// attributes

#define __fallthrough   __attribute__((fallthrough))
#define __packed        __attribute__((packed))
#define force_inline    __attribute__((always_inline)) inline
#define __noreturn      __attribute__((noreturn))
#define __aligned(n)    __attribute__((aligned(n)))

#define MIN(a, b)   ((a) < (b) ? (a) : (b))
#define MAX(a, b)   ((a) > (b) ? (a) : (b))
#define ALIGN_UP(x, a)      (((x) + (a) - 1) & ~((a) - 1))
/* A long returned by a function giving either an address or -errno holds an error */
#define IS_ERR_VALUE(x) ((unsigned long) (x) >= (unsigned long) -4095)
#define ALIGN_DOWN(x, a)    ((x) & ~((a) - 1))

#define IN_BOUNDS(LEFT, A, RIGHT)   ((LEFT) < (A) && (A) < (RIGHT))
#define IN_BOUNDS_EQ(LEFT, A, RIGHT) ((LEFT) <= (A) && (A) <= (RIGHT))

#define ABS(A)  ((A) >= 0 ? (A) : -(A))
#define SGN(A)  ((A) >= 0 ? 1 : -1)

#define ARR_SIZE(arr)   ((sizeof(arr)) / (sizeof(arr[0])))

#define LOW_OFFSET(off)     ((off) & 0xff)
#define HIGH_OFFSET(off)    (((off) >> 8) & 0xff)
#define low_16(addr)        (uint16_t)(((addr) & 0xFFFF));
#define high_16(addr)       (uint16_t)(((addr) >> 16) & 0xFFFF);

#define BIT(N)              (0x01 << (N)) 

#endif