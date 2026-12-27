/* TCP on a loopback that loses and reorders packets: everything arrives, once and in order */

#include "tcp.h"

static size_t size;

static int sender(void *arg)
{
    int fd = *(int *) arg;

    send_pattern(fd, size);
    CHECK_EQ(shutdown(fd, SHUT_WR), 0);
    recv_pattern(fd, size / 4);
    close(fd);
    return 0;
}

/* size bytes one way and a quarter of them back */
static void transfer(int loss, int delay, size_t n)
{
    struct sockaddr_in a;
    int l = listener(&a, 1), c, s;
    long t = now_ms();
    pid_t pid;
    char x;

    size = n;
    netem(loss, delay);
    c = client(&a);
    s = accept(l, NULL, NULL);
    CHECK(s >= 0);
    pid = spawn(sender, &c);
    close(c);
    recv_pattern(s, n);
    CHECK_EQ(read(s, &x, 1), 0);
    send_pattern(s, n / 4);
    close(s);
    wait_ok(pid);
    close(l);
    netem(0, 0);
    printf("loss %d%% delay %d%%: %lu KB in %ld ms\n", loss, delay, (unsigned long) n / 1000, now_ms() - t);
}

static void reset_netem(void)
{
    netem(0, 0);
}

int main(void)
{
    atexit(reset_netem);
    transfer(0, 20, 1000000);
    transfer(2, 0, 1000000);
    transfer(5, 10, 500000);
    /* No more than this: the timer doubles at every loss in a row, and with 20% a transfer
       took longer than the 30 seconds of the runner once in tens of times */
    transfer(10, 0, 30000);
    return 0;
}
