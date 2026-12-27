#ifndef _LIBC_LOCK_H
#define _LIBC_LOCK_H

/* Locks of the libc: a word, 0 when free. They cost nothing until there is a second thread */

#ifdef BUTOS_HOSTTEST
#define LOCK(l)     ((void) (l))
#define UNLOCK(l)   ((void) (l))
#else
/* Set by the first pthread_create */
extern int __libc_threaded;
void __lock(volatile int *);
void __unlock(volatile int *);

#define LOCK(l)     do { if (__libc_threaded) __lock(l); } while (0)
#define UNLOCK(l)   do { if (__libc_threaded) __unlock(l); } while (0)
#endif

/* Taken by fork, so that the child finds what they protect in order */
extern volatile int __malloc_lock, __stdio_list_lock, __atexit_lock, __keys_lock;
/* In the child: the streams that the threads left behind had locked */
void __stdio_reset_locks(void);

#endif
