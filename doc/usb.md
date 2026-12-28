# USB

`src/drivers/usb/`: keyboards, mice, tablets and disks, behind hubs too, on any of the four
kinds of controller. Devices can be plugged in and out at any time. Other devices (network
cards, printers...) are found, listed and left alone.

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
| `storage.c` | sticks and other disks                                       |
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
* **Disks** (Bulk-Only Transport, SCSI commands) are `sda`-`sdd`, with partitions `sda1`...
  (`fs/blk.c`). Filesystems never sleep, so bulk transfers are *polled*: `usb_bulk` calls the
  interrupt handler of the controller in a loop until the data is there. So are the requests
  that follow an error (`usb_control_polled`). The thread may be asleep in the middle of a
  control transfer, so each controller has two queues, its own and the polled one.
  A command that fails is tried three times; `sync` also empties the memory of the disk. If a
  disk is pulled out while it is mounted, whoever uses it gets EIO until `umount`; its name is
  free again after that.
* **BIOS.** Most use the controllers to make USB keyboards look like PS/2 ones. Each
  driver takes its controller from it before touching anything else.
* **EHCI** only speaks high speed. A port with something slower is handed over to the
  companion controller (UHCI, OHCI), or the device is behind a hub that translates.

To add a driver for another kind of device: a `struct usb_driver` in the table `drivers` of
`usb.c`. There are control and bulk transfers and interrupt IN pipes.

## Starting from a stick

The disk image is written as it is, over everything the stick contains:

    sudo dd if=qemu/vhdd.img of=/dev/sdX bs=4M conv=fsync

The computer needs a BIOS, or an UEFI with the compatibility mode (CSM) turned on: there is
no loader for UEFI. The kernel mounts the root from the disk whose first sector is the one
the BIOS read (`memmap_boot_record`: the signature of the disk is a checksum of the kernel),
waits 30 seconds for it, and stops if it doesn't come: it never falls back on another disk.
Two sticks with the same image are the same to it.

## Trying it

    make run USB=xhci           # or ehci, ohci, uhci: keyboard and tablet
    make test-usb               # every controller QEMU has, a minute or two
    make test-usb CASES="uhci"  # one of them, log in build/usb/uhci.log

`scripts/test_usb.py` drives the machine from outside through QMP: keys, characters on
the console, repetition, buttons, wheel, tablet, devices unplugged while a key is down
and plugged in again, hubs one after the other, machines without a PS/2 controller, kernel
memory before and after. The cases `disk-*` start from a USB disk on each controller, with
another butos on the IDE one that must be left alone, while a keyboard is plugged in and out;
then a stick with a bad sector is mounted and pulled out while it is in use. The second boot of `make test` has a USB keyboard and mouse too.
In the guest, `evtest` prints the events of `/dev/input`.

## Limits

* It has run in QEMU, on seven emulated controllers, and on one real computer, an old
  ThinkPad started from a stick. QEMU has no low speed devices, no
  USB 2 hubs and no BIOS that holds on to a controller: low speed, the split transactions
  of `ehci.c` and the handover are written from the specifications, and no test covers them.
* No isochronous transfers, no suspend.
* While a disk works the whole system waits for it, and sticks are slow. Those of USB 3 are
  only used one command at a time (no UAS).
* Disks: sectors of 512 bytes only, four at a time, up to 2 TiB; a card has to be in its
  reader when this is plugged in.
* Hubs of USB 3 work through their USB 2 half, which takes keyboards and mice anyway.
* Controllers whose registers are above 4 GiB are ignored.
* Media keys other than volume and mute, joysticks, multitouch and pressure are ignored.
