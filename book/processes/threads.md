# Threads and futexes

A program may want to do several things at once *on the same data*: a browser downloads an image while you scroll the page. With processes, the data would have to go back and forth. Threads share all the memory; the difficulty is to not step on each other's toes.

## In the kernel, almost nothing

Since the kernel already [keeps processes and threads apart](scheduler), creating a thread is easier than `fork`. There is no address space to clone and no files to copy: a kernel stack, a trapframe with the starting address and the stack that the program has prepared, and into the queue.

```c [src/proc/proc.c]
    t->tf->eflags = EFLAGS_IF;
    t->tf->eip = entry;
    t->tf->useresp = sp;
    thread_setup_context(t);
    sched_enqueue(t);
```

The rest of what programmers call threads, the `pthread` functions, is in the C library: it allocates the stack with `mmap`, keeps the result for `pthread_join`, calls destructors.

### Variables of each thread

`errno` is a global variable, but two threads that fail at the same time must not overwrite it for each other. Each thread needs its own copy, reached quickly. On i386 the trick is the segment register `%gs`: every thread has a segment that begins at a block of its own, and the kernel changes it at each switch. `%gs:0` is the same instruction for everybody and gives a different address to each. The keyword `__thread` of the compiler is built on this.

What is shared turns into a problem for the kernel too. While a thread sleeps in `read`, another may close the same file. The kernel must hold on to the file until the call ends, and look up again everything else that it knew about the process.

## Locks, mostly without the kernel

Two threads execute `count++`. Each reads the value, adds one, writes it. If the switch happens in between, an increment is lost. A *mutex* lets one at a time through.

Asking the kernel at every lock would be expensive: hundreds of cycles, for something that almost always finds the door open. The solution is the *futex*, fast user-space mutex. The lock is an integer in the memory of the program:

- 0: free
- 1: taken
- 2: taken, and somebody may be waiting

Taking a free lock is one instruction of the processor, compare-and-swap: "if it's 0, write 1", in a single step that nobody can break. No system call. Releasing it is another exchange. Only when the value says that someone is waiting does the kernel get involved:

```c [userland/libc/src/thread/sync.c]
    /* Whoever takes it next may destroy it: after the exchange only its address is used */
    if (__sync_lock_test_and_set(&m->__lock, 0) == 2)
        __futex_wake(&m->__lock, 1);
```

## Sleeping on a number

The kernel offers just two operations. `FUTEX_WAKE` wakes up those who sleep on an address. `FUTEX_WAIT` puts to sleep, *but only if the memory still holds a given value*:

```c [src/proc/futex.c]
    if (copy_from_user(&now, (void *) addr, sizeof(now)))
        return -EFAULT;
    if (now != val)
        return -EAGAIN;
```

Why the condition? Think of a thread that finds the lock taken and decides to sleep. Before it gets to the kernel, the owner releases the lock and wakes up everyone. There is nobody yet. Then our thread goes to sleep, and no one will ever wake it. Checking the value inside the kernel, where no other thread can get in between, closes the gap.

The kernel knows nothing about mutexes. It doesn't even know that the lock exists until someone waits on it: there is nothing to create or destroy. Condition variables, semaphores, read-write locks and `pthread_join` are all built with these two operations.

## Which address?

The key of a futex isn't simply the address. Two processes may share a piece of memory mapped at different addresses, and a lock in there must work. For shared memory, the kernel uses the [object](../memory/cow-and-mmap) and the position inside it.

## Limits

There is one processor, so threads never run at the same moment: they are useful to structure a program and to wait for several things, not to go faster. Sleepers are woken in the order of arrival, without priorities.

## Try it

```sh
cat > race.c <<'END'
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
volatile long count;
pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
int use_lock;
long next(long n) { return n + 1; }
void *work(void *arg)
{
    for (int i = 0; i < 20000000; i++) {
        if (use_lock) pthread_mutex_lock(&m);
        count = next(count);
        if (use_lock) pthread_mutex_unlock(&m);
    }
    return arg;
}
int main(int argc, char **argv)
{
    pthread_t a, b;
    use_lock = argc > 1;
    pthread_create(&a, NULL, work, NULL);
    pthread_create(&b, NULL, work, NULL);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    printf("%ld\n", count);
    return 0;
}
END
cc -o race race.c && ./race; ./race; ./race lock
```

Without the lock the result should be 40000000, and it's millions less. When the timer arrives between the reading of `count` and the writing, the thread goes on, later, with an old value, and erases all that the other one has counted in the meantime. The function `next` is there to make the interval longer: with a simple `count++` the error is still there, but so rare that a test would hardly find it.

## Sources

`src/proc/futex.c`, `src/proc/proc.c`, `userland/libc/src/thread/sync.c`, `include/uapi/butos/thread.h`
