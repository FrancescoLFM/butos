/* Threads of the libc: creation, joining, synchronization, data of each thread, fork */

#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "t.h"

#define OK(cond) CHECK(cond, "%s", #cond)

#define N       8
#define ROUNDS  2000

static __thread int tls_zero;
static __thread int tls_set = 41;
static __thread char tls_big[600] __attribute__((aligned(64))) = "big";

static struct timespec after_ms(clockid_t clock, long ms)
{
    struct timespec t;

    clock_gettime(clock, &t);
    t.tv_nsec += ms * 1000000L;
    t.tv_sec += t.tv_nsec / 1000000000L;
    t.tv_nsec %= 1000000000L;
    return t;
}

/* ---- basics ---- */

static void *twice(void *arg)
{
    return (void *) ((long) arg * 2);
}

static void *leave(void *arg)
{
    pthread_exit(arg);
}

static void *own_data(void *arg)
{
    long id = (long) arg, bad = 0;

    bad += tls_zero != 0 || tls_set != 41 || strcmp(tls_big, "big") || ((unsigned long) tls_big & 63);
    for (int i = 0; i < 50; i++) {
        tls_zero = tls_set = (int) id;
        errno = (int) id + 100;
        sprintf(tls_big, "thread %ld", id);
        sched_yield();
        bad += tls_zero != id || tls_set != id || errno != id + 100 || strtol(tls_big + 7, NULL, 10) != id;
    }
    return (void *) bad;
}

static void basics(void)
{
    pthread_t t[N];
    void *r;
    pthread_attr_t a;
    size_t size;

    OK(pthread_equal(pthread_self(), pthread_self()));
    OK(pthread_join(pthread_self(), NULL) == EDEADLK);
    for (long i = 0; i < N; i++)
        OK(pthread_create(&t[i], NULL, i & 1 ? twice : leave, (void *) i) == 0);
    for (long i = 0; i < N; i++)
        OK(pthread_join(t[i], &r) == 0 && (long) r == (i & 1 ? i * 2 : i));

    errno = 7;
    for (long i = 0; i < N; i++)
        OK(pthread_create(&t[i], NULL, own_data, (void *) (i + 1)) == 0);
    for (int i = 0; i < N; i++)
        OK(pthread_join(t[i], &r) == 0 && r == NULL);
    OK(errno == 7 && tls_zero == 0 && tls_set == 41 && !strcmp(tls_big, "big"));

    pthread_attr_init(&a);
    OK(pthread_attr_setstacksize(&a, 100) == EINVAL);
    OK(pthread_attr_setstacksize(&a, 65536) == 0 && pthread_attr_getstacksize(&a, &size) == 0 && size == 65536);
    OK(pthread_create(&t[0], &a, twice, (void *) 4) == 0);
    OK(pthread_join(t[0], &r) == 0 && (long) r == 8);
    r = malloc(65536);
    OK(pthread_attr_setstack(&a, r, 65536) == 0 && pthread_create(&t[0], &a, own_data, (void *) 4) == 0);
    OK(pthread_join(t[0], &r) == 0 && r == NULL);
}

/* Many threads that nobody joins: their stacks (2 MiB) must go away */
static sem_t gone;

static void *detached(void *arg)
{
    (void) arg;
    sem_post(&gone);
    return NULL;
}

static void detaching(void)
{
    pthread_attr_t a;
    pthread_t t;

    sem_init(&gone, 0, 0);
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    for (int i = 0; i < 3000; i++) {
        int err = pthread_create(&t, i & 1 ? &a : NULL, detached, NULL);

        if (err) {
            OK(err == 0);
            return;
        }
        if (!(i & 1))
            OK(pthread_detach(t) == 0);
        sem_wait(&gone);
    }
}

/* ---- synchronization ---- */

static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t c = PTHREAD_COND_INITIALIZER;
static pthread_rwlock_t rw = PTHREAD_RWLOCK_INITIALIZER;
static pthread_spinlock_t spin;
static pthread_barrier_t barrier;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static int counter, spun, pair[2], broken, turn, serial, inits;

static void init(void)
{
    sched_yield();
    inits++;
}

static void *contend(void *arg)
{
    long id = (long) arg;

    pthread_once(&once, init);
    if (inits != 1)
        broken++;
    if (pthread_barrier_wait(&barrier) == PTHREAD_BARRIER_SERIAL_THREAD)
        __sync_fetch_and_add(&serial, 1);
    for (int i = 0; i < ROUNDS; i++) {
        int v;

        pthread_mutex_lock(&m);
        v = counter;
        if (i % 64 == 0)
            sched_yield();
        counter = v + 1;
        pthread_mutex_unlock(&m);
        pthread_spin_lock(&spin);
        spun++;
        pthread_spin_unlock(&spin);
        if (id == 0) {
            pthread_rwlock_wrlock(&rw);
            pair[0]++;
            if (i % 64 == 0)
                sched_yield();
            pair[1]++;
            pthread_rwlock_unlock(&rw);
        } else {
            pthread_rwlock_rdlock(&rw);
            if (pair[0] != pair[1])
                broken++;
            pthread_rwlock_unlock(&rw);
        }
    }
    /* one after the other */
    pthread_mutex_lock(&m);
    while (turn != id)
        pthread_cond_wait(&c, &m);
    turn++;
    pthread_cond_broadcast(&c);
    pthread_mutex_unlock(&m);
    return NULL;
}

static void *try_locks(void *arg)
{
    struct timespec soon = after_ms(CLOCK_REALTIME, 30);
    pthread_mutex_t *errorcheck = arg;

    OK(pthread_mutex_trylock(&m) == EBUSY);
    OK(pthread_mutex_timedlock(&m, &soon) == ETIMEDOUT);
    OK(pthread_mutex_unlock(errorcheck) == EPERM);
    OK(pthread_rwlock_tryrdlock(&rw) == EBUSY && pthread_rwlock_trywrlock(&rw) == EBUSY);
    return NULL;
}

static void synchronization(void)
{
    pthread_t t[N];
    pthread_mutexattr_t a;
    pthread_condattr_t ca;
    pthread_mutex_t rec, chk;
    pthread_cond_t mono;
    struct timespec when;

    pthread_spin_init(&spin, 0);
    pthread_barrier_init(&barrier, NULL, N);
    for (long i = 0; i < N; i++)
        OK(pthread_create(&t[i], NULL, contend, (void *) i) == 0);
    for (int i = 0; i < N; i++)
        pthread_join(t[i], NULL);
    OK(counter == N * ROUNDS && spun == N * ROUNDS && broken == 0);
    OK(turn == N && serial == 1 && inits == 1);

    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&rec, &a);
    OK(pthread_mutex_lock(&rec) == 0 && pthread_mutex_lock(&rec) == 0 && pthread_mutex_trylock(&rec) == 0);
    OK(pthread_mutex_unlock(&rec) == 0 && pthread_mutex_unlock(&rec) == 0 && pthread_mutex_unlock(&rec) == 0);
    OK(pthread_mutex_unlock(&rec) == EPERM);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_ERRORCHECK);
    pthread_mutex_init(&chk, &a);
    OK(pthread_mutex_lock(&chk) == 0 && pthread_mutex_lock(&chk) == EDEADLK);

    pthread_mutex_lock(&m);
    pthread_rwlock_wrlock(&rw);
    pthread_create(&t[0], NULL, try_locks, &chk);
    pthread_join(t[0], NULL);
    pthread_rwlock_unlock(&rw);

    pthread_condattr_init(&ca);
    OK(pthread_condattr_setclock(&ca, CLOCK_MONOTONIC) == 0);
    pthread_cond_init(&mono, &ca);
    when = after_ms(CLOCK_MONOTONIC, 50);
    OK(pthread_cond_timedwait(&mono, &m, &when) == ETIMEDOUT);
    clock_gettime(CLOCK_MONOTONIC, &when);
    when.tv_sec--;
    OK(pthread_cond_timedwait(&mono, &m, &when) == ETIMEDOUT);
    OK(pthread_mutex_unlock(&m) == 0);
}

/* ---- semaphores ---- */

static sem_t empty, full;
static int slot;

static void *producer(void *arg)
{
    (void) arg;
    for (int i = 1; i <= 500; i++) {
        sem_wait(&empty);
        slot = i;
        sem_post(&full);
    }
    return NULL;
}

static void semaphores(void)
{
    pthread_t t;
    int sum = 0, v;
    struct timespec soon;
    sem_t *shared;
    pid_t pid;

    sem_init(&empty, 0, 1);
    sem_init(&full, 0, 0);
    pthread_create(&t, NULL, producer, NULL);
    for (int i = 0; i < 500; i++) {
        sem_wait(&full);
        sum += slot;
        sem_post(&empty);
    }
    pthread_join(t, NULL);
    OK(sum == 500 * 501 / 2);
    OK(sem_getvalue(&empty, &v) == 0 && v == 1);
    OK(sem_trywait(&full) == -1 && errno == EAGAIN);
    soon = after_ms(CLOCK_REALTIME, 30);
    OK(sem_timedwait(&full, &soon) == -1 && errno == ETIMEDOUT);

    /* between processes */
    shared = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    sem_init(&shared[0], 1, 0);
    sem_init(&shared[1], 1, 0);
    pid = fork();
    if (pid == 0) {
        sem_wait(&shared[0]);
        sem_post(&shared[1]);
        _exit(0);
    }
    sem_post(&shared[0]);
    soon = after_ms(CLOCK_REALTIME, 5000);
    OK(sem_timedwait(&shared[1], &soon) == 0);
    waitpid(pid, NULL, 0);
}

/* ---- keys ---- */

static pthread_key_t key, again;
static int destroyed, repeats;

static void destroy(void *v)
{
    destroyed += *(int *) v;
    free(v);
}

static void set_again(void *v)
{
    if (++repeats < 3)
        pthread_setspecific(again, v);
}

static void *use_key(void *arg)
{
    int *v = malloc(sizeof *v);

    *v = (int) (long) arg;
    if (pthread_getspecific(key) != NULL)
        return (void *) 1;
    pthread_setspecific(key, v);
    if (*v == 1)
        pthread_setspecific(again, v);
    sched_yield();
    return (void *) (long) (pthread_getspecific(key) != v);
}

static void key_values(void)
{
    pthread_t t[3];
    pthread_key_t k;
    void *r;

    OK(pthread_key_create(&key, destroy) == 0 && pthread_key_create(&again, set_again) == 0);
    for (long i = 0; i < 3; i++)
        pthread_create(&t[i], NULL, use_key, (void *) (i + 1));
    for (int i = 0; i < 3; i++)
        OK(pthread_join(t[i], &r) == 0 && r == NULL);
    OK(destroyed == 6 && repeats == 3);
    pthread_setspecific(key, &k);
    pthread_key_delete(key);
    OK(pthread_key_create(&k, NULL) == 0 && k == key && pthread_getspecific(k) == NULL);
}

/* ---- the libc under threads ---- */

static FILE *out;

static void *stress(void *arg)
{
    long id = (long) arg, bad = 0;
    unsigned char *p[32] = { NULL };
    unsigned seed = (unsigned) id;

    for (int i = 0; i < 3000; i++) {
        int k = rand_r(&seed) % 32;
        size_t n = (size_t) rand_r(&seed) % 600 + 1;

        if (p[k] && p[k][0] != (unsigned char) (id * 32 + k))
            bad++;
        if (i % 3 == 0) {
            p[k] = realloc(p[k], n);
        } else {
            free(p[k]);
            p[k] = malloc(n);
        }
        memset(p[k], (int) (id * 32 + k), n);
        if (i % 10 == 0)
            fprintf(out, "%ld:%s:%d\n", id, "some text to be kept in one piece", i);
    }
    for (int k = 0; k < 32; k++)
        free(p[k]);
    return (void *) bad;
}

static void library(void)
{
    pthread_t t[N];
    char line[128];
    int lines = 0, bad = 0;
    void *r;

    out = tmpfile();
    OK(out != NULL);
    for (long i = 0; i < N; i++)
        pthread_create(&t[i], NULL, stress, (void *) i);
    for (int i = 0; i < N; i++)
        OK(pthread_join(t[i], &r) == 0 && r == NULL);
    rewind(out);
    while (fgets(line, sizeof line, out)) {
        int id, n = 0;

        lines++;
        if (sscanf(line, "%d:some text to be kept in one piece:%*d\n%n", &id, &n) != 1 || n == 0)
            bad++;
    }
    OK(lines == N * 300 && bad == 0);
    fclose(out);
}

/* ---- fork ---- */

static volatile int stop;
static int prepared, in_parent, in_child;

static void on_prepare(void) { prepared++; }
static void on_parent(void) { in_parent++; }
static void on_child(void) { in_child++; }

static void *allocate(void *arg)
{
    (void) arg;
    while (!stop) {
        free(malloc(100));
        fprintf(stderr, "%s", "");
    }
    return NULL;
}

static void *forker(void *arg)
{
    int st;
    pid_t pid = fork();

    (void) arg;
    if (pid == 0) {
        /* The only thread left: when it ends, so does the process */
        free(malloc(5000));
        pthread_exit(NULL);
    }
    return (void *) (long) !(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0);
}

static void forking(void)
{
    pthread_t t[2], f;
    void *r;

    OK(pthread_atfork(on_prepare, on_parent, on_child) == 0);
    for (int i = 0; i < 2; i++)
        pthread_create(&t[i], NULL, allocate, NULL);
    for (int i = 0; i < 40; i++) {
        int st = -1;
        pid_t pid = fork();

        if (pid == 0) {
            char *p = malloc(300);

            fprintf(stderr, "%s", "");
            free(p);
            /* and it can have threads of its own */
            if (pthread_create(&f, NULL, twice, (void *) 21) || pthread_join(f, &r) || (long) r != 42)
                _exit(1);
            _exit(in_child == 1 && in_parent == i ? 0 : 2);
        }
        OK(waitpid(pid, &st, 0) == pid && st == 0);
    }
    OK(prepared == 40 && in_parent == 40);
    pthread_create(&f, NULL, forker, NULL);
    OK(pthread_join(f, &r) == 0 && r == NULL);
    stop = 1;
    for (int i = 0; i < 2; i++)
        pthread_join(t[i], NULL);
}

/* ---- end of the process ---- */

static void *join_main(void *arg)
{
    void *r;

    if (pthread_join((pthread_t) arg, &r) == 0 && (long) r == 5)
        printf("joined\n");
    return NULL;
}

/* The process ends, with status 0 and its buffers written, when its last thread does */
static void last_thread(void)
{
    int fds[2], st;
    char buf[32];
    ssize_t n;
    pid_t pid;

    pipe(fds);
    fflush(NULL);
    pid = fork();
    if (pid == 0) {
        pthread_t t;

        dup2(fds[1], 1);
        pthread_create(&t, NULL, join_main, (void *) pthread_self());
        pthread_exit((void *) 5);
    }
    close(fds[1]);
    n = read(fds[0], buf, sizeof buf);
    OK(n == 7 && !memcmp(buf, "joined\n", 7));
    OK(waitpid(pid, &st, 0) == pid && st == 0);
}

int main(void)
{
    basics();
    detaching();
    synchronization();
    semaphores();
    key_values();
    library();
    forking();
    last_thread();
    return t_done("pthread");
}
