#ifndef DRIVERS_INPUT_H
#define DRIVERS_INPUT_H

#include <include/def.h>
#include <fs/file.h>
#include <butos/input.h>

/*
 * Input devices: a driver fills a struct input_dev, registers it and reports
 * what happens with input_event(), ending every packet with input_sync().
 * Each one is /dev/input/event<n>, with the Linux evdev interface. Devices may
 * come and go: /dev/input/keyboard and /dev/input/mouse are always there, and
 * report what happens on all those of their kind.
 */

#define INPUT_DEVS_MAX      16

#define INPUT_BITS(n)       (((n) + 31) / 32)

#define INPUT_AXES          2       /* absolute: ABS_X and ABS_Y */
#define INPUT_ALL_RANGE     65535   /* maximum of the axes of input_mouse, the minimum is 0 */

struct input_client;

struct input_dev {
    const char *name;
    const char *phys;
    struct input_id id;
    /* What it can report */
    uint32_t ev[INPUT_BITS(EV_CNT)];
    uint32_t key[INPUT_BITS(KEY_CNT)];
    uint32_t rel[INPUT_BITS(REL_CNT)];
    uint32_t abs[INPUT_BITS(ABS_CNT)];
    uint32_t led[INPUT_BITS(LED_CNT)];
    struct input_absinfo axis[INPUT_AXES];  /* minimum and maximum of ABS_X, ABS_Y... */
    /* Lights the leds of led_on, without sleeping; NULL if it has none */
    void (*set_leds)(struct input_dev *dev);
    /* &input_keyboard or &input_mouse, or NULL */
    struct input_dev *all;

    /* Kept by input.c */
    uint32_t key_down[INPUT_BITS(KEY_CNT)];
    uint32_t led_on;
    struct input_client *clients;   /* open files */
    struct input_client *grab;      /* the only one getting events, or NULL */
};

static inline void input_set_bit(uint32_t *map, unsigned bit)
{
    map[bit / 32] |= 1u << (bit % 32);
}

static inline int input_test_bit(const uint32_t *map, unsigned bit)
{
    return (map[bit / 32] >> (bit % 32)) & 1;
}

extern struct input_dev input_keyboard, input_mouse;

void input_init(void);
/* Gives dev the first free number: 0, or -ENOSPC */
int input_register(struct input_dev *dev);
/* Releases the keys that are down; the files opened on it get -ENODEV. dev is free afterwards */
void input_unregister(struct input_dev *dev);
int input_exists(int n);

/* From interrupt handlers (interrupts disabled) */
void input_event(struct input_dev *dev, unsigned type, unsigned code, int value);
/* A key: value is 1 pressed or 0 released; pressed again without a release is a repetition */
void input_key(struct input_dev *dev, unsigned code, int pressed);
void input_sync(struct input_dev *dev);

/* Opens /dev/input/event<n>, or one of the two above */
int input_open(int n, struct file *f);
int input_open_dev(struct input_dev *dev, struct file *f);

#endif
