/*
 * The console of butos for the kdrive X servers, in place of the virtual
 * terminals of linux.c: there is only one, which stops drawing while the
 * server runs. The keyboard and the mouse are taken by evdev.c.
 */
#ifdef HAVE_CONFIG_H
#include <kdrive-config.h>
#endif
#include "kdrive.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>

extern KdPointerDriver LinuxEvdevMouseDriver;
extern KdKeyboardDriver LinuxEvdevKeyboardDriver;

/* kinput.c, not static for this */
extern struct KdConfigDevice *kdConfigKeyboards;
extern struct KdConfigDevice *kdConfigPointers;

extern const char *kdGlobalXkbRules;
extern const char *kdGlobalXkbLayout;
extern const char *kdGlobalXkbOptions;

static int console = -1;

static int
ButosInit(void)
{
    console = open("/dev/console", O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (console < 0)
        console = open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (console < 0)
        FatalError("Can't open the console: %s\n", strerror(errno));

    return 1;
}

static void
ButosEnable(void)
{
    if (ioctl(console, KDSETMODE, KD_GRAPHICS) < 0)
        FatalError("Can't have the screen of the console: %s\n", strerror(errno));
}

static void
ButosDisable(void)
{
    ioctl(console, KDSETMODE, KD_TEXT);
}

static void
ButosFini(void)
{
    if (console >= 0)
        close(console);
    console = -1;
}

/* The layout of the console, unless there is an option for it. "it-mac" is "it" for a
   keyboard with two keys swapped, which the kernel has already put back */
static void
DefaultLayout(void)
{
    static char name[16];
    int fd = open("/dev/console", O_RDWR | O_NOCTTY | O_CLOEXEC);

    if (fd < 0)
        fd = open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (!kdGlobalXkbRules)
        kdGlobalXkbRules = "evdev";
    if (!kdGlobalXkbOptions)
        kdGlobalXkbOptions = "terminate:ctrl_alt_bksp";
    if (!kdGlobalXkbLayout && fd >= 0 && ioctl(fd, KDGETKEYMAP, name) == 0) {
        name[strcspn(name, "-")] = '\0';
        kdGlobalXkbLayout = name;
    }
    if (fd >= 0)
        close(fd);
}

void
KdOsAddInputDrivers(void)
{
    static Bool done;

    KdAddPointerDriver(&LinuxEvdevMouseDriver);
    KdAddKeyboardDriver(&LinuxEvdevKeyboardDriver);

    if (done)
        return;
    done = TRUE;
    DefaultLayout();
    /* These two have the events of every device, also of those plugged in later */
    if (!kdConfigKeyboards)
        KdAddConfigKeyboard((char *) "evdev,,device=/dev/input/keyboard");
    if (!kdConfigPointers)
        KdAddConfigPointer((char *) "evdev,,device=/dev/input/mouse");
}

static void
ButosBell(int volume, int pitch, int duration)
{
}

KdOsFuncs ButosFuncs = {
    .Init = ButosInit,
    .Enable = ButosEnable,
    .Disable = ButosDisable,
    .Fini = ButosFini,
    .Bell = ButosBell,
};

void
OsVendorInit(void)
{
    KdOsInit(&ButosFuncs);
}
