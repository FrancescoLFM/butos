# Keyboard and mouse

`src/drivers/input/`, with the interface of Linux: event codes, `struct input_event` and
the `EVIOC*` requests of `<butos/input.h>` have the same values, so programs written for
evdev only need the header.

| device                | what                                                     |
|-----------------------|----------------------------------------------------------|
| `/dev/input/keyboard` | every keyboard: `EV_KEY` with the positions of the keys, `EV_LED` |
| `/dev/input/mouse`    | every mouse and tablet: `REL_X`, `REL_Y`, `REL_WHEEL`, buttons, `ABS_X`, `ABS_Y` |
| `/dev/input/event<n>` | one device: the PS/2 keyboard and mouse, if there are any, then the USB ones |

Programs should open the first two: they are always there, and have the events of devices
that are plugged in later. The axes of tablets go from 0 to 65535 there, whatever their own range
is. An `event<n>` goes away with its device: its readers get `ENODEV`, and the number is
used again.

They belong to root and the group `input`, 0660: who can read them sees every key.

* `read` returns whole events, `EV_SYN` ends each group of them; `poll` and `O_NONBLOCK`
  work. Every open file has its own queue; if it overflows the reader gets `SYN_DROPPED`.
* `EVIOCGRAB` gives the events to one open file only. While the keyboard is grabbed the
  console doesn't get its keys. Closing the file releases it.

| file      | contents                                                      |
|-----------|---------------------------------------------------------------|
| `input.c` | devices, queues of the readers, requests, the two devices that merge the others |
| `ps2.c`   | 8042 controller, shared by the two devices                    |
| `mouse.c` | detection of the wheel, packets into events                   |
| `../keyboard.c` | PS/2 scancodes into key codes, key codes into characters for the console |
| `../usb/hid.c` | USB devices (`doc/usb.md`)                               |

`evtest [device]...` prints the events. `tests/kernel/input.c` reads those that
`scripts/run_tests.sh` injects through the QEMU monitor.
