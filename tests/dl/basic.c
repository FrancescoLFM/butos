/* What the program and its libraries see of each other */
#include <dlfcn.h>
#include <link.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include "auth.h"
#include "dl.h"

static __thread int mine = 33;
static __thread long long aligned __attribute__((aligned(64))) = 44;

int overridden(void)
{
    return 200;
}

static __attribute__((constructor)) void start(void)
{
    note('m');
}

static void *thread(void *arg)
{
    CHECK(mine == 33 && aligned == 44 && ((unsigned long) &aligned & 63) == 0);
    CHECK(one_tls == 11 && two_tls == 22 && *two_tls_addr() == 22 && two_tls_addr() == &two_tls);
    for (int i = 0; i < 100; i++)
        CHECK(one_big[i] == 0);
    memset(one_big, 1, sizeof one_big);
    one_tls = (int) (long) arg;
    for (int i = 0; i < 1000; i++)
        CHECK(one_tls_next() == (int) (long) arg + i + 1);
    CHECK(mine == 33 && two_tls == 22);
    return arg;
}

static int visit(struct dl_phdr_info *info, size_t size, void *data)
{
    int *seen = data, load = 0;

    CHECK(size == sizeof *info && info->dlpi_phnum > 0);
    for (int i = 0; i < info->dlpi_phnum; i++)
        load += info->dlpi_phdr[i].p_type == PT_LOAD;
    CHECK(load > 0);
    if (seen[0]++ == 0)
        CHECK(info->dlpi_name[0] == '\0' && info->dlpi_addr == 0);
    seen[1] += strstr(info->dlpi_name, "libone.so.1") != NULL;
    seen[2] += strstr(info->dlpi_name, "libc.so.1") != NULL;
    return 0;
}

int main(int argc, char **argv)
{
    pthread_t t[4];
    int seen[3] = { 0 }, st;
    void *res;
    Dl_info info;
    pid_t pid;

    /* Those who are needed first */
    CHECK(!strcmp(order, "21m"));

    /* One copy of each variable and one address of each function */
    CHECK(two_shared == 2 && two_value() == 2);
    two_shared = 5;
    CHECK(two_value() == 5);
    CHECK(one_points_to_two() == two_value && one_table[0] == two_value && one_table[1] == one_calls);
    /* The program comes first */
    CHECK(one_calls() == 205);
    CHECK(!one_weak());

    CHECK(stdout != NULL && environ != NULL && getenv("PATH") == getenv("PATH"));
    CHECK(setenv("DL_TEST", "x", 1) == 0 && !strcmp(getenv("DL_TEST"), "x"));

    for (long i = 0; i < 4; i++)
        CHECK(pthread_create(&t[i], NULL, thread, (void *) (i * 10000)) == 0);
    for (long i = 0; i < 4; i++)
        CHECK(pthread_join(t[i], &res) == 0 && res == (void *) (i * 10000));
    CHECK(one_tls == 11 && two_tls == 22 && one_big[0] == 0);
    CHECK(((unsigned long) &aligned & 63) == 0);

    /* A function whose address isn't used here: else it would be that of a jump in the program */
    CHECK(dladdr((char *) dlsym(RTLD_DEFAULT, "one_weak") + 1, &info));
    CHECK(strstr(info.dli_fname, "/libone.so.1") && !strcmp(info.dli_sname, "one_weak"));
    CHECK(!dladdr(&argc, &info));
    CHECK(dl_iterate_phdr(visit, seen) == 0);
    CHECK(seen[0] == 4 && seen[1] == 1 && seen[2] == 1);

    /* Code and constants can't be written */
    pid = fork();
    if (pid == 0) {
        *(volatile fn_t *) &one_table[0] = NULL;
        _exit(0);
    }
    CHECK(waitpid(pid, &st, 0) == pid && WIFSIGNALED(st) && WTERMSIG(st) == SIGSEGV);

    /* Destructors: the opposite order */
    if (argc == 1) {
        char line[64] = "";
        FILE *p;

        fflush(NULL);
        snprintf(line, sizeof line, "%s end", argv[0][0] == '/' ? argv[0] : "/test/dl/basic");
        p = popen(line, "r");
        CHECK(p && fgets(line, sizeof line, p) && !strcmp(line, "end one\n"));
        CHECK(fgets(line, sizeof line, p) && !strcmp(line, "end two\n"));
        CHECK(!fgets(line, sizeof line, p) && pclose(p) == 0);
    }
    return 0;
}
