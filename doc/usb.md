# USB

`src/drivers/usb/`: keyboards, mice and tablets, behind hubs too, on any of the four
kinds of controller. Devices can be plugged in and out at any time. Other devices (disks,
network cards...) are found, listed and left alone.

What they send goes to `/dev/input` (`doc/input.md`) and, for keyboards, to the console:
programs don't see any difference with PS/2 ones.

    $ cat /proc/usb
    1-1     high    0627:0001       hid     QEMU USB Tablet
    1-2     full    0409:55aa       hub     QEMU USB Hub
    1-2.1   full    0627:0001       hid     QEMU USB Keyboard

One line for each device: number of the controller, ports on the way to it, speed,
vendor and product, drivers (`-` if there is none), name.

## Files

| file      | contents                                                      |
|-----------|---------------------------------------------------------------|
| `usb.h`   | what is between the parts: devices, pipes, operations of the controllers and of the drivers |
| `usb.c`   | requests, enumeration, hubs, the kernel thread                 |
| `hid.c`   | keyboards, mice, tablets                                       |
| `uhci.c`  | USB 1, Intel and VIA                                           |
| `ohci.c`  | USB 1, everybody else                                          |
| `ehci.c`  | USB 2                                                          |
| `xhci.c`  | USB 3, and every other speed                                   |

## How it works

* **The thread.** Everything that has to wait (resets, control transfers, probing and
  removing) runs in one kernel thread, `usb` (`kthread_create`), so there is no locking.
  Interrupt handlers only set flags and call `usb_kick`. The boot doesn't wait for it.
* **Data** comes from interrupt IN endpoints ("pipes"): the controller asks the device every
  few milliseconds, and `usb_pipe_done` calls the driver from the interrupt handler. An
  endpoint that halts is started again by the thread, three times at most in a row.
* **HID.** Reports are read as the report descriptor of the device says (`parse`), not in
  the fixed format of the BIOS, which is only used when there is no descriptor to
  understand. An interface may be a keyboard, a pointer or both. Keyboards don't repeat keys
  by themselves: `hid.c` does it after 400 ms, 25 times a second.
* **BIOS.** Most use the controllers to make USB keyboards look like PS/2 ones. Each
  driver takes its controller from it before touching anything else.
* **EHCI** only speaks high speed. A port with something slower is handed over to the
  companion controller (UHCI, OHCI), or the device is behind a hub that translates.

To add a driver for another kind of device: a `struct usb_driver` in the table `drivers` of
`usb.c`. There are control transfers and interrupt IN pipes; disks would need bulk ones.

## Trying it

    make run USB=xhci           # or ehci, ohci, uhci: keyboard and tablet
    make test-usb               # every controller QEMU has, about a minute
    make test-usb CASES="uhci"  # one of them, log in build/usb/uhci.log

`scripts/test_usb.py` drives the machine from outside through QMP: keys, characters on
the console, repetition, buttons, wheel, tablet, devices unplugged while a key is down
and plugged in again, hubs one after the other, machines without a PS/2 controller, kernel
memory before and after. The second boot of `make test` has a USB keyboard and mouse too.
In the guest, `evtest` prints the events of `/dev/input`.

## Limits

* It has only run in QEMU, on seven emulated controllers. QEMU has no low speed devices, no
  USB 2 hubs and no BIOS that holds on to a controller: low speed, the split transactions
  of `ehci.c` and the handover are written from the specifications and never tried.
* Interrupt IN and control transfers only. No bulk, no isochronous, no suspend.
* Hubs of USB 3 work through their USB 2 half, which takes keyboards and mice anyway.
* Controllers whose registers are above 4 GiB are ignored.
* Media keys other than volume and mute, joysticks, multitouch and pressure are ignored.
