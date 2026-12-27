/* <dlfcn.h> */
#include <dlfcn.h>
#include <pthread.h>
#include "auth.h"
#include "dl.h"

#define LIB "/test/dl/lib/"

static int (*next)(void), (*big_used)(void);

static void *thread(void *arg)
{
    for (int i = 1; i <= 50; i++)
        CHECK(next() == 100 + i);
    CHECK(big_used() == 50);
    CHECK(dlopen(LIB "none.so", RTLD_NOW) == NULL && dlerror() != NULL);
    return arg;
}

static void *opener(void *arg)
{
    void *h = dlopen(LIB "plug.so", RTLD_NOW);

    CHECK(h != NULL && dlsym(h, "plug_next") != NULL && dlclose(h) == 0);
    return arg;
}

int main(void)
{
    pthread_t t[8];
    void *h, *h2, *self;
    const char *err;
    int st;
    pid_t pid;

    CHECK(dlerror() == NULL);
    CHECK(dlopen(LIB "none.so", RTLD_NOW) == NULL);
    err = dlerror();
    CHECK(err != NULL && strstr(err, "none.so") && dlerror() == NULL);
    CHECK(dlopen("libnone.so.1", RTLD_NOW) == NULL && dlerror() != NULL);
    CHECK(dlopen("/etc/passwd", RTLD_NOW) == NULL && strstr(dlerror(), "ELF"));
    CHECK(dlopen("/dev/null", RTLD_NOW) == NULL && dlerror() != NULL);
    CHECK(dlopen("/test/dl/bin/hello", RTLD_NOW) == NULL && dlerror() != NULL);
    CHECK(dlopen(LIB "plug.so", RTLD_NOW | RTLD_NOLOAD) == NULL && dlerror() != NULL);

    /* These fail after something was mapped, and leave nothing */
    for (int i = 0; i < 20; i++) {
        CHECK(dlopen(LIB "badsym.so", RTLD_NOW) == NULL && strstr(dlerror(), "nobody_has_this"));
        CHECK(dlopen(LIB "badneed.so", RTLD_NOW) == NULL && strstr(dlerror(), "libgone.so.1"));
    }

    h = dlopen(LIB "plug.so", RTLD_NOW);
    CHECK(h != NULL && !strcmp(order, "21p"));
    CHECK(dlopen(LIB "plug.so", RTLD_LAZY) == h && !strcmp(order, "21p"));
    CHECK(dlopen(LIB "../lib/plug.so", RTLD_LAZY | RTLD_NOLOAD) == h);
    CHECK(((int (*)(void)) dlsym(h, "plug_two"))() == 9);
    *(int *) dlsym(h, "plug_data") = 10;
    two_shared = 5;
    CHECK(((int (*)(void)) dlsym(h, "plug_two"))() == 15);
    CHECK(dlsym(h, "nothing") == NULL && strstr(dlerror(), "nothing"));
    CHECK(dlsym((void *) 0x1234, "plug_two") == NULL && dlerror() != NULL);
    /* It also finds what the library needs */
    CHECK(dlsym(h, "two_value") == NULL || dlsym(h, "two_value") == (void *) two_value);

    /* Variables of each thread, in a library that came when some thread was already there */
    next = (int (*)(void)) dlsym(h, "plug_next");
    big_used = (int (*)(void)) dlsym(h, "plug_big_used");
    CHECK(next() == 101 && big_used() == 1);
    for (int i = 0; i < 8; i++)
        CHECK(pthread_create(&t[i], NULL, i & 1 ? opener : thread, NULL) == 0);
    for (int i = 0; i < 8; i++)
        CHECK(pthread_join(t[i], NULL) == 0);
    CHECK(next() == 102 && *(char *) dlsym(h, "plug_big") == 1);
    pid = fork();
    if (pid == 0)
        _exit(next() == 103 && dlopen(LIB "plug.so", RTLD_NOW) == h ? 0 : 1);
    CHECK(waitpid(pid, &st, 0) == pid && st == 0);

    /* A constructor that calls fork: afterwards other threads can use dlopen, in both processes */
    h2 = dlopen(LIB "plugfork.so", RTLD_NOW);
    CHECK(h2 != NULL);
    pid = *(pid_t *) dlsym(h2, "fork_result");
    alarm(10);
    CHECK(pthread_create(&t[0], NULL, opener, NULL) == 0 && pthread_join(t[0], NULL) == 0);
    alarm(0);
    if (pid == 0)
        _exit(0);
    CHECK(waitpid(pid, &st, 0) == pid && st == 0);

    /* RTLD_LOCAL and RTLD_GLOBAL */
    self = dlopen(NULL, RTLD_NOW);
    CHECK(self != NULL && dlsym(self, "one_calls") == (void *) one_calls);
    CHECK(dlsym(self, "plug_only_here") == NULL && dlsym(RTLD_DEFAULT, "plug_only_here") == NULL);
    (void) dlerror();
    CHECK(dlopen(LIB "plugdep.so", RTLD_NOW) == NULL && strstr(dlerror(), "plug_only_here"));
    CHECK(dlopen(LIB "plug.so", RTLD_NOW | RTLD_GLOBAL) == h);
    CHECK(dlsym(RTLD_DEFAULT, "plug_only_here") != NULL);
    h2 = dlopen(LIB "plugdep.so", RTLD_NOW);
    CHECK(h2 != NULL && ((int (*)(void)) dlsym(h2, "plugdep"))() == 78);
    CHECK(dlclose(h2) == 0 && dlclose(h) == 0 && dlerror() == NULL);
    return 0;
}
