#include <sys/syscall.h>
#include <proc/proc.h>
#include <proc/sched.h>
#include <arch/pit.h>
#include <arch/uaccess.h>
#include <mm/vmm.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/time.h>

#define NSEC_PER_TICK   (1000000000L / BUTOS_HZ)
/* Longest sleep in ticks (about 248 days at 100 Hz) */
#define SLEEP_MAX_TICKS 0x7FFFFFFFu

int timespec_to_ticks(const struct timespec *ts, uint32_t *n)
{
    if (ts->tv_sec < 0 || ts->tv_nsec < 0 || ts->tv_nsec >= 1000000000L)
        return -EINVAL;
    if ((uint32_t) ts->tv_sec >= SLEEP_MAX_TICKS / BUTOS_HZ)
        *n = SLEEP_MAX_TICKS;
    else
        *n = (uint32_t) ts->tv_sec * BUTOS_HZ + (uint32_t) ((ts->tv_nsec + NSEC_PER_TICK - 1) / NSEC_PER_TICK);

    return 0;
}

long sys_nanosleep(const void *ureq, void *urem)
{
    struct timespec req, rem;
    uint32_t start = ticks, want;
    int err;

    if (copy_from_user(&req, ureq, sizeof(req)))
        return -EFAULT;
    err = timespec_to_ticks(&req, &want);
    if (err)
        return err;
    if (want == 0)
        return 0;
    /* Sleep at least the whole interval: the current tick is partly gone */
    want++;

    for (;;) {
        uint32_t elapsed = ticks - start;

        if (elapsed >= want)
            return 0;
        err = sleep_on(NULL, want - elapsed);
        if (err == -EINTR) {
            elapsed = ticks - start;
            if (urem != NULL) {
                uint32_t left = elapsed < want ? want - elapsed : 0;

                rem.tv_sec = (__b_time_t) (left / BUTOS_HZ);
                rem.tv_nsec = (long) (left % BUTOS_HZ) * NSEC_PER_TICK;
                if (copy_to_user(urem, &rem, sizeof(rem)))
                    return -EFAULT;
            }
            return -EINTR;
        }
    }
}

long sys_clock_gettime(int clock, void *uts)
{
    struct timespec ts;
    uint32_t t;

    switch (clock) {
    case CLOCK_REALTIME:
        time_realtime(&ts);
        break;
    case CLOCK_MONOTONIC:
        time_monotonic(&ts);
        break;
    case CLOCK_PROCESS_CPUTIME_ID:
    case CLOCK_THREAD_CPUTIME_ID:
        t = clock == CLOCK_THREAD_CPUTIME_ID ? current_thread->cputime : current->utime + current->stime;
        ts.tv_sec = (__b_time_t) (t / BUTOS_HZ);
        ts.tv_nsec = (long) (t % BUTOS_HZ) * NSEC_PER_TICK;
        break;
    default:
        return -EINVAL;
    }

    return copy_to_user(uts, &ts, sizeof(ts));
}

long sys_clock_settime(int clock, const void *uts)
{
    struct timespec ts;

    if (clock != CLOCK_REALTIME)
        return -EINVAL;
    if (!is_root())
        return -EPERM;
    if (copy_from_user(&ts, uts, sizeof(ts)))
        return -EFAULT;
    if (ts.tv_sec < 0 || ts.tv_nsec < 0 || ts.tv_nsec >= 1000000000L)
        return -EINVAL;
    time_set_realtime(&ts);

    return 0;
}

long sys_times(void *ubuf)
{
    struct tms t;

    if (ubuf != NULL) {
        t.tms_utime = (__b_clock_t) current->utime;
        t.tms_stime = (__b_clock_t) current->stime;
        t.tms_cutime = (__b_clock_t) current->cutime;
        t.tms_cstime = (__b_clock_t) current->cstime;
        if (copy_to_user(ubuf, &t, sizeof(t)))
            return -EFAULT;
    }

    return (long) ticks;
}

static void ticks_to_timeval(uint32_t t, struct timeval *tv)
{
    tv->tv_sec = (__b_time_t) (t / BUTOS_HZ);
    tv->tv_usec = (__b_suseconds_t) (t % BUTOS_HZ) * (1000000 / BUTOS_HZ);
}

long sys_getrusage(int who, void *uusage)
{
    struct rusage ru;

    memset(&ru, 0, sizeof(ru));
    if (who == RUSAGE_SELF) {
        ticks_to_timeval(current->utime, &ru.ru_utime);
        ticks_to_timeval(current->stime, &ru.ru_stime);
        ru.ru_maxrss = current->mm ? (long) current->mm->resident * 4 : 0;
    } else if (who == RUSAGE_CHILDREN) {
        ticks_to_timeval(current->cutime, &ru.ru_utime);
        ticks_to_timeval(current->cstime, &ru.ru_stime);
    } else {
        return -EINVAL;
    }

    return copy_to_user(uusage, &ru, sizeof(ru));
}
