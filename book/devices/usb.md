# USB

The keyboard connector of old PCs had one interrupt line and one register to read. With USB, to know that a key was pressed you need a driver for the controller, one for the bus, one for the keyboard; you need DMA, negotiation, timeouts. It is the price of plugging anything in, at any moment. Here it's about 4,700 lines.

<Diagram name="usb" />

## The bus

USB is a tree. At the root there is a *controller* in the computer; *hubs* multiply the ports; at the ends there are the devices. Devices never speak first: the controller asks, they answer. Even "a key was pressed" is the answer to a question asked every few milliseconds. The controller does the asking on its own, reading lists that the driver has prepared in memory.

Each device has numbered *endpoints*, like doors. Door 0 is there on all of them and is used for questions and commands. A keyboard has another one, from which the reports about the keys come out.

## Four controllers

In twenty years there have been four standards for the controller: UHCI and OHCI for USB 1, EHCI for USB 2, xHCI for USB 3. They do the same things with completely different data structures. In butos each is a file that fills a table of operations:

```c [src/drivers/usb/usb.h]
struct usb_hc_ops {
    const char *name;
    /* PORT_*, forgetting that it had changed */
    int (*port_status)(struct usb_hc *, int port);
```

It is the same method as the [file systems](../files/vfs). Everything above doesn't know which controller it is using.

The four differ in who does the work, too. With UHCI the driver has to schedule every millisecond of the bus. An xHCI knows about devices, hubs and speeds, and receives commands like "address this device".

## Meeting a device

What happens when you plug in a keyboard:

1. The port reports a change. The driver resets it, and so finds the speed.
2. The device answers at address 0, where all new ones are. It's given a free number.
3. It is asked who it is: manufacturer, model, and the list of its *interfaces*.
4. For each interface, the kernel looks for a driver that wants it.
5. The driver opens the endpoint and the reports begin to arrive.

Between one step and the next you have to wait, tens of milliseconds at times. An interrupt handler can't sleep. For this there is a *kernel thread*, `usb`: a thread like the others, with no process around it and that never goes to user mode. Interrupts take note and wake it up; it does everything that takes time. Since it is alone, there is nobody to fight over the data with.

## A device that describes itself

A report from a mouse is a few bytes. Which one is the wheel? It depends on the model. The device itself tells: on request it gives a *report descriptor*, a small program in a language of its own that says "three buttons of one bit, five bits of padding, then X and Y of 8 bits, from -127 to 127".

`hid.c` interprets it. Butos can use a graphics tablet without having ever heard of it, because it said "absolute position, from 0 to 32767". Most simple systems skip this part and ask devices to use the fixed format made for the BIOS, which has no wheel and no tablets.

## Disks

A USB stick has two more doors, one in each direction, for *bulk* transfers: large amounts of data, with no promise about when. What passes through them is a conversation in three steps, always the same. The kernel sends a 31-byte packet with a command ("read 128 sectors from number 4096"), the data goes one way or the other, the stick answers with 13 bytes that say how it went. The commands are those of SCSI, the disks of the servers of the 1980s.

There was one difficulty. In butos [file systems never sleep](../files/disk-and-cache), while everything in USB does. So disks don't use the thread: who asks for a sector keeps looking at the controller until the data is there. And since the thread may be asleep halfway through a request to the same controller, each driver keeps two of everything: one for those who sleep, one for those who can't.

Butos can start from a stick. The kernel has to find again, by itself, the disk the BIOS had read it from: it keeps the first sector, which has a signature, and compares it with that of every disk that shows up. If none matches it stops, instead of writing on a disk that belongs to another system.

## Limits

Only keyboards, mice, tablets, disks and hubs work. And almost everything has been tried only in QEMU, on seven emulated controllers. The one real computer so far is an old ThinkPad, which starts from a stick. Some parts, such as low speed devices and taking the controller away from the BIOS, were written from the specifications, and no test covers them. `doc/usb.md` says which ones.

## Try it

```sh
make run USB=xhci
```

and inside:

```sh
cat /proc/usb
dmesg | grep usb
```

Keyboard and pointer are now USB devices. `make test-usb` tries all the controllers, plugging and unplugging devices from outside; it takes about a minute.

## Sources

`src/drivers/usb/usb.c`, `src/drivers/usb/hid.c`, `src/drivers/usb/xhci.c`, `src/drivers/usb/uhci.c`, `doc/usb.md`
