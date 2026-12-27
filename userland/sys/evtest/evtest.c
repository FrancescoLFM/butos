/*
 * evtest [DEVICE...]: prints what the input devices say, up to an interrupt.
 * Without arguments, /dev/input/keyboard and /dev/input/mouse: all of them.
 * One line for each event: device, type, code and value.
 */
#include <butos/input.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define DEVICES_MAX     16

static const char *type_name(unsigned type)
{
    switch (type) {
    case EV_SYN:
        return "syn";
    case EV_KEY:
        return "key";
    case EV_REL:
        return "rel";
    case EV_ABS:
        return "abs";
    case EV_LED:
        return "led";
    default:
        return "other";
    }
}

static const char *base(const char *path)
{
    const char *slash = strrchr(path, '/');

    return slash != NULL ? slash + 1 : path;
}

int main(int argc, char **argv)
{
    static char *all[] = { "/dev/input/keyboard", "/dev/input/mouse" };
    struct pollfd fds[DEVICES_MAX];
    char **paths = argc > 1 ? argv + 1 : all;
    int n = argc > 1 ? argc - 1 : 2, left = n;

    if (n > DEVICES_MAX || (argc > 1 && argv[1][0] == '-'))
        errx(2, "usage: evtest [DEVICE...]");
    setvbuf(stdout, NULL, _IOLBF, 0);
    for (int i = 0; i < n; i++) {
        char name[128];

        fds[i].fd = open(paths[i], O_RDONLY | O_NONBLOCK);
        fds[i].events = POLLIN;
        if (fds[i].fd < 0 || ioctl(fds[i].fd, EVIOCGNAME(sizeof(name)), name) < 0)
            err(1, "%s", paths[i]);
        printf("%s: %s\n", base(paths[i]), name);
    }
    while (left > 0) {
        if (poll(fds, (nfds_t) n, -1) < 0)
            err(1, "poll");
        for (int i = 0; i < n; i++) {
            struct input_event ev[32];
            ssize_t r;

            if (fds[i].fd < 0 || fds[i].revents == 0)
                continue;
            r = read(fds[i].fd, ev, sizeof(ev));
            if (r < 0 && errno == EAGAIN)
                continue;
            if (r <= 0) {
                printf("%s: %s\n", base(paths[i]), errno == ENODEV ? "unplugged" : strerror(errno));
                close(fds[i].fd);
                fds[i].fd = -1;
                left--;
                continue;
            }
            for (size_t k = 0; k < (size_t) r / sizeof(ev[0]); k++)
                if (ev[k].type != EV_SYN)
                    printf("%s: %s %u %d\n", base(paths[i]), type_name(ev[k].type), ev[k].code, (int) ev[k].value);
        }
    }

    return 1;
}
