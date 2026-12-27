/* /dev/input: what the devices say of themselves, and the events that
   scripts/run_tests.sh keeps sending to the machine (Scroll Lock and mouse
   movements of 5, 3) */
#include "rt.h"
#include <butos/input.h>
#include <butos/poll.h>

/* The PS/2 ones, and those that merge the events of them all: QEMU sends its own
   to the USB devices, if there are any */
#define KEYBOARD        "/dev/input/event0"
#define MOUSE           "/dev/input/event1"
#define ALL_KEYBOARDS   "/dev/input/keyboard"
#define ALL_MICE        "/dev/input/mouse"

static int has(const unsigned char *map, int bit)
{
    return (map[bit / 8] >> (bit % 8)) & 1;
}

static void test_info(void)
{
    unsigned char bits[KEY_CNT / 8];
    struct input_id id;
    struct input_event ev;
    char name[64];
    int fd, v;

    fd = sc3(open, KEYBOARD, O_RDWR | O_NONBLOCK, 0);
    CHECK(fd >= 0);
    CHECK_EQ(sc3(ioctl, fd, EVIOCGVERSION, &v), 0);
    CHECK_EQ(v, EV_VERSION);
    CHECK_EQ(sc3(ioctl, fd, EVIOCGID, &id), 0);
    CHECK_EQ(id.bustype, BUS_I8042);
    CHECK(sc3(ioctl, fd, EVIOCGNAME(sizeof(name)), name) > 1);
    CHECK_EQ(sc3(ioctl, fd, EVIOCGNAME(4), name), 4);
    CHECK_EQ(sc3(ioctl, fd, EVIOCGBIT(0, sizeof(bits)), bits), 4);
    CHECK(has(bits, EV_KEY) && has(bits, EV_LED) && !has(bits, EV_REL));
    CHECK_EQ(sc3(ioctl, fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits), sizeof(bits));
    CHECK(has(bits, KEY_A) && has(bits, KEY_102ND) && has(bits, KEY_UP) && !has(bits, BTN_LEFT));
    CHECK_EQ(sc3(ioctl, fd, EVIOCGABS(0), bits), -EINVAL);
    CHECK_EQ(sc3(ioctl, fd, 0x1234, 0), -ENOTTY);
    CHECK_EQ(sc3(ioctl, fd, EVIOCGID, 0xC0000000), -EFAULT);
    CHECK_EQ(sc3(read, fd, &ev, sizeof(ev) - 1), -EINVAL);

    /* Leds */
    ev.type = EV_LED;
    ev.code = LED_CAPSL;
    ev.value = 1;
    CHECK_EQ(sc3(write, fd, &ev, sizeof(ev)), sizeof(ev));
    CHECK_EQ(sc3(ioctl, fd, EVIOCGLED(4), &v), 4);
    CHECK_EQ(v, 1 << LED_CAPSL);
    ev.value = 0;
    CHECK_EQ(sc3(write, fd, &ev, sizeof(ev)), sizeof(ev));
    sc1(close, fd);

    fd = sc3(open, MOUSE, O_RDONLY, 0);
    CHECK(fd >= 0);
    CHECK_EQ(sc3(ioctl, fd, EVIOCGBIT(EV_REL, sizeof(bits)), bits), 4);
    CHECK(has(bits, REL_X) && has(bits, REL_Y) && has(bits, REL_WHEEL));
    CHECK_EQ(sc3(ioctl, fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits), sizeof(bits));
    CHECK(has(bits, BTN_LEFT) && has(bits, BTN_RIGHT) && has(bits, BTN_MIDDLE) && !has(bits, KEY_A));
    sc1(close, fd);
}

static void test_merged(void)
{
    unsigned char bits[KEY_CNT / 8];
    struct input_id id;
    struct input_event ev = { .type = EV_LED, .code = LED_NUML, .value = 1 };
    int fd, one, v;

    fd = sc3(open, ALL_KEYBOARDS, O_RDWR | O_NONBLOCK, 0);
    CHECK(fd >= 0);
    CHECK_EQ(sc3(ioctl, fd, EVIOCGID, &id), 0);
    CHECK_EQ(id.bustype, BUS_VIRTUAL);
    CHECK_EQ(sc3(ioctl, fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits), sizeof(bits));
    CHECK(has(bits, KEY_A) && has(bits, KEY_102ND));
    /* Leds of one are leds of all */
    CHECK_EQ(sc3(write, fd, &ev, sizeof(ev)), sizeof(ev));
    one = sc3(open, KEYBOARD, O_RDONLY, 0);
    CHECK_EQ(sc3(ioctl, one, EVIOCGLED(4), &v), 4);
    CHECK_EQ(v, 1 << LED_NUML);
    ev.value = 0;
    CHECK_EQ(sc3(write, fd, &ev, sizeof(ev)), sizeof(ev));
    CHECK_EQ(sc3(ioctl, one, EVIOCGLED(4), &v), 4);
    CHECK_EQ(v, 0);
    sc1(close, one);
    sc1(close, fd);

    /* The axes of a tablet have the same range, whatever it is */
    fd = sc3(open, ALL_MICE, O_RDONLY, 0);
    CHECK(fd >= 0);
    CHECK_EQ(sc3(ioctl, fd, EVIOCGBIT(EV_REL, sizeof(bits)), bits), 4);
    CHECK(has(bits, REL_X) && has(bits, REL_Y) && has(bits, REL_WHEEL));
    CHECK_EQ(sc3(ioctl, fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits), sizeof(bits));
    CHECK(has(bits, BTN_LEFT) && !has(bits, KEY_A));
    sc1(close, fd);

    CHECK_EQ(sc3(open, "/dev/input/event15", O_RDONLY, 0), -ENOENT);
}

/* Next event of that type and code, 0 if none comes for ten seconds */
static int next(int fd, int type, int code, struct input_event *ev)
{
    struct pollfd p = { fd, POLLIN, 0 };

    for (;;) {
        if (sc3(poll, &p, 1, 10000) != 1)
            return 0;
        CHECK_EQ(p.revents, POLLIN);
        CHECK_EQ(sc3(read, fd, ev, sizeof(*ev)), sizeof(*ev));
        if (ev->type == type && ev->code == code)
            return 1;
    }
}

static void test_events(void)
{
    struct input_event ev;
    struct pollfd p;
    int kbd, mouse, other;

    mouse = sc3(open, ALL_MICE, O_RDONLY, 0);
    CHECK(next(mouse, EV_REL, REL_X, &ev));
    CHECK(ev.value > 0 && ev.value % 5 == 0);
    CHECK(next(mouse, EV_REL, REL_Y, &ev));
    CHECK(ev.value > 0 && ev.value % 3 == 0);
    CHECK(next(mouse, EV_SYN, SYN_REPORT, &ev));

    kbd = sc3(open, ALL_KEYBOARDS, O_RDONLY, 0);
    CHECK(next(kbd, EV_KEY, KEY_SCROLLLOCK, &ev));
    CHECK(next(kbd, EV_KEY, KEY_SCROLLLOCK, &ev));

    /* Grabbed by one, silent for the others */
    other = sc3(open, ALL_MICE, O_RDONLY | O_NONBLOCK, 0);
    CHECK_EQ(sc3(ioctl, mouse, EVIOCGRAB, 1), 0);
    CHECK_EQ(sc3(ioctl, other, EVIOCGRAB, 1), -EBUSY);
    CHECK_EQ(sc3(ioctl, other, EVIOCGRAB, 0), -EINVAL);
    while (sc3(read, other, &ev, sizeof(ev)) > 0)
        ;
    CHECK(next(mouse, EV_REL, REL_X, &ev));
    CHECK_EQ(sc3(read, other, &ev, sizeof(ev)), -EAGAIN);
    /* It ends with whoever did it */
    sc1(close, mouse);
    p.fd = other;
    p.events = POLLIN;
    CHECK_EQ(sc3(poll, &p, 1, 10000), 1);
    CHECK_EQ(sc3(ioctl, other, EVIOCGRAB, 1), 0);
    sc1(close, other);
    sc1(close, kbd);
}

int main(int argc, char **argv, char **envp)
{
    (void) argc; (void) argv; (void) envp;
    test_info();
    test_merged();
    test_events();
    return 0;
}
