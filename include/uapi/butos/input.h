#ifndef _BUTOS_INPUT_H
#define _BUTOS_INPUT_H

/*
 * Input devices (/dev/input/event<n>): the events, codes and requests of the
 * Linux <linux/input.h>, those butos uses or that programs commonly name.
 *
 * read() returns whole struct input_event records; a packet of changes that
 * belong together ends with EV_SYN/SYN_REPORT.
 */

#include <butos/time.h>
#include <butos/types.h>

struct input_event {
    struct timeval time;    /* CLOCK_REALTIME, or as set by EVIOCSCLOCKID */
    unsigned short type;
    unsigned short code;
    int value;              /* EV_KEY: 0 released, 1 pressed, 2 repeated */
};

struct input_id {
    unsigned short bustype;
    unsigned short vendor;
    unsigned short product;
    unsigned short version;
};

struct input_absinfo {
    int value;
    int minimum;
    int maximum;
    int fuzz;
    int flat;
    int resolution;
};

#define EV_VERSION              0x010001

/* Requests; _IOC(dir, 'E', nr, size) as on Linux */
#define _EVIOC(dir, nr, size)   (((unsigned) (dir) << 30) | ((unsigned) (size) << 16) | ('E' << 8) | (nr))
#define EVIOCGVERSION           _EVIOC(2, 0x01, sizeof(int))
#define EVIOCGID                _EVIOC(2, 0x02, sizeof(struct input_id))
#define EVIOCGREP               _EVIOC(2, 0x03, 2 * sizeof(unsigned))
#define EVIOCSREP               _EVIOC(1, 0x03, 2 * sizeof(unsigned))
#define EVIOCGNAME(len)         _EVIOC(2, 0x06, len)
#define EVIOCGPHYS(len)         _EVIOC(2, 0x07, len)
#define EVIOCGUNIQ(len)         _EVIOC(2, 0x08, len)
#define EVIOCGPROP(len)         _EVIOC(2, 0x09, len)
#define EVIOCGKEY(len)          _EVIOC(2, 0x18, len)    /* keys held now, as a bitmap */
#define EVIOCGLED(len)          _EVIOC(2, 0x19, len)
#define EVIOCGSND(len)          _EVIOC(2, 0x1a, len)
#define EVIOCGSW(len)           _EVIOC(2, 0x1b, len)
#define EVIOCGBIT(ev, len)      _EVIOC(2, 0x20 + (ev), len) /* codes of that type (types if 0) */
#define EVIOCGABS(abs)          _EVIOC(2, 0x40 + (abs), sizeof(struct input_absinfo))
#define EVIOCSABS(abs)          _EVIOC(1, 0xc0 + (abs), sizeof(struct input_absinfo))
#define EVIOCGRAB               _EVIOC(1, 0x90, sizeof(int)) /* nonzero: events for this file only */
#define EVIOCREVOKE             _EVIOC(1, 0x91, sizeof(int))
#define EVIOCSCLOCKID           _EVIOC(1, 0xa0, sizeof(int))

/* Event types */
#define EV_SYN                  0x00
#define EV_KEY                  0x01
#define EV_REL                  0x02
#define EV_ABS                  0x03
#define EV_MSC                  0x04
#define EV_SW                   0x05
#define EV_LED                  0x11
#define EV_SND                  0x12
#define EV_REP                  0x14
#define EV_FF                   0x15
#define EV_PWR                  0x16
#define EV_MAX                  0x1f
#define EV_CNT                  (EV_MAX + 1)

#define SYN_REPORT              0
#define SYN_CONFIG              1
#define SYN_MT_REPORT           2
#define SYN_DROPPED             3   /* the reader was too slow: events were lost */
#define SYN_MAX                 0xf
#define SYN_CNT                 (SYN_MAX + 1)

/* Relative axes */
#define REL_X                   0x00
#define REL_Y                   0x01
#define REL_Z                   0x02
#define REL_RX                  0x03
#define REL_RY                  0x04
#define REL_RZ                  0x05
#define REL_HWHEEL              0x06
#define REL_DIAL                0x07
#define REL_WHEEL               0x08
#define REL_MISC                0x09
#define REL_MAX                 0x0f
#define REL_CNT                 (REL_MAX + 1)

/* Absolute axes */
#define ABS_X                   0x00
#define ABS_Y                   0x01
#define ABS_Z                   0x02
#define ABS_RX                  0x03
#define ABS_RY                  0x04
#define ABS_RZ                  0x05
#define ABS_THROTTLE            0x06
#define ABS_RUDDER              0x07
#define ABS_WHEEL               0x08
#define ABS_GAS                 0x09
#define ABS_BRAKE               0x0a
#define ABS_PRESSURE            0x18
#define ABS_DISTANCE            0x19
#define ABS_TILT_X              0x1a
#define ABS_TILT_Y              0x1b
#define ABS_MISC                0x28
#define ABS_MAX                 0x3f
#define ABS_CNT                 (ABS_MAX + 1)

#define MSC_SCAN                0x04
#define MSC_MAX                 0x07
#define LED_NUML                0x00
#define LED_CAPSL               0x01
#define LED_SCROLLL             0x02
#define LED_COMPOSE             0x03
#define LED_MAX                 0x0f
#define LED_CNT                 (LED_MAX + 1)
#define REP_DELAY               0x00
#define REP_PERIOD              0x01
#define REP_MAX                 0x01
#define SND_MAX                 0x07
#define SW_MAX                  0x10
#define ID_BUS                  0
#define ID_VENDOR               1
#define ID_PRODUCT              2
#define ID_VERSION              3
#define BUS_USB                 0x03
#define BUS_VIRTUAL             0x06
#define BUS_I8042               0x11

/* Mouse buttons */
#define BTN_MISC                0x100
#define BTN_0                   0x100
#define BTN_MOUSE               0x110
#define BTN_LEFT                0x110
#define BTN_RIGHT               0x111
#define BTN_MIDDLE              0x112
#define BTN_SIDE                0x113
#define BTN_EXTRA               0x114
#define BTN_FORWARD             0x115
#define BTN_BACK                0x116
#define BTN_TASK                0x117
#define BTN_JOYSTICK            0x120
#define BTN_DIGI                0x140
#define BTN_TOOL_PEN            0x140
#define BTN_TOOL_FINGER         0x145
#define BTN_TOUCH               0x14a
#define BTN_STYLUS              0x14b
#define BTN_STYLUS2             0x14c

/* Keys, by their position on a US keyboard */
#define KEY_RESERVED            0
#define KEY_ESC                 1
#define KEY_1                   2
#define KEY_2                   3
#define KEY_3                   4
#define KEY_4                   5
#define KEY_5                   6
#define KEY_6                   7
#define KEY_7                   8
#define KEY_8                   9
#define KEY_9                   10
#define KEY_0                   11
#define KEY_MINUS               12
#define KEY_EQUAL               13
#define KEY_BACKSPACE           14
#define KEY_TAB                 15
#define KEY_Q                   16
#define KEY_W                   17
#define KEY_E                   18
#define KEY_R                   19
#define KEY_T                   20
#define KEY_Y                   21
#define KEY_U                   22
#define KEY_I                   23
#define KEY_O                   24
#define KEY_P                   25
#define KEY_LEFTBRACE           26
#define KEY_RIGHTBRACE          27
#define KEY_ENTER               28
#define KEY_LEFTCTRL            29
#define KEY_A                   30
#define KEY_S                   31
#define KEY_D                   32
#define KEY_F                   33
#define KEY_G                   34
#define KEY_H                   35
#define KEY_J                   36
#define KEY_K                   37
#define KEY_L                   38
#define KEY_SEMICOLON           39
#define KEY_APOSTROPHE          40
#define KEY_GRAVE               41
#define KEY_LEFTSHIFT           42
#define KEY_BACKSLASH           43
#define KEY_Z                   44
#define KEY_X                   45
#define KEY_C                   46
#define KEY_V                   47
#define KEY_B                   48
#define KEY_N                   49
#define KEY_M                   50
#define KEY_COMMA               51
#define KEY_DOT                 52
#define KEY_SLASH               53
#define KEY_RIGHTSHIFT          54
#define KEY_KPASTERISK          55
#define KEY_LEFTALT             56
#define KEY_SPACE               57
#define KEY_CAPSLOCK            58
#define KEY_F1                  59
#define KEY_F2                  60
#define KEY_F3                  61
#define KEY_F4                  62
#define KEY_F5                  63
#define KEY_F6                  64
#define KEY_F7                  65
#define KEY_F8                  66
#define KEY_F9                  67
#define KEY_F10                 68
#define KEY_NUMLOCK             69
#define KEY_SCROLLLOCK          70
#define KEY_KP7                 71
#define KEY_KP8                 72
#define KEY_KP9                 73
#define KEY_KPMINUS             74
#define KEY_KP4                 75
#define KEY_KP5                 76
#define KEY_KP6                 77
#define KEY_KPPLUS              78
#define KEY_KP1                 79
#define KEY_KP2                 80
#define KEY_KP3                 81
#define KEY_KP0                 82
#define KEY_KPDOT               83
#define KEY_ZENKAKUHANKAKU      85
#define KEY_102ND               86
#define KEY_F11                 87
#define KEY_F12                 88
#define KEY_RO                  89
#define KEY_KPENTER             96
#define KEY_RIGHTCTRL           97
#define KEY_KPSLASH             98
#define KEY_SYSRQ               99
#define KEY_RIGHTALT            100
#define KEY_LINEFEED            101
#define KEY_HOME                102
#define KEY_UP                  103
#define KEY_PAGEUP              104
#define KEY_LEFT                105
#define KEY_RIGHT               106
#define KEY_END                 107
#define KEY_DOWN                108
#define KEY_PAGEDOWN            109
#define KEY_INSERT              110
#define KEY_DELETE              111
#define KEY_MACRO               112
#define KEY_MUTE                113
#define KEY_VOLUMEDOWN          114
#define KEY_VOLUMEUP            115
#define KEY_POWER               116
#define KEY_KPEQUAL             117
#define KEY_KPPLUSMINUS         118
#define KEY_PAUSE               119
#define KEY_SCALE               120
#define KEY_KPCOMMA             121
#define KEY_LEFTMETA            125
#define KEY_RIGHTMETA           126
#define KEY_COMPOSE             127
#define KEY_MAX                 0x2ff
#define KEY_CNT                 (KEY_MAX + 1)

#endif
