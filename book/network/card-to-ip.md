# From the card to IP

A network carries packets: up to 1500 bytes, which may arrive or not, in order or not. Everything else, from the web page to the remote shell, is built by software on top. We start from the bottom.

<Diagram name="network" />

## The card

The driver is for the Intel 8254x (`e1000`), which QEMU emulates. Like the disk, the card reads and writes memory on its own. The meeting point is a *ring*: an array of 128 descriptors, used in a circle, each with the address of a buffer.

To receive, the driver fills the ring with empty buffers. The card writes the packets as they arrive, marks the descriptor and raises an interrupt. To send, it goes the other way:

```c [src/drivers/e1000.c]
    d->cmd = TXD_EOP | TXD_IFCS | TXD_RS;
    e->tx_next = (e->tx_next + 1) % TX_DESCS;
    __asm__ __volatile__ ("" : : : "memory");
    wr(e, TDT, e->tx_next);
```

The third line does nothing, on purpose: it forbids the compiler from moving the writes to the descriptor after the last one, which tells the card "go up to here". If the order changed, the card would send a descriptor not yet written.

And if the ring is full? The packet is thrown away. In a network this is allowed, and those above know it.

## Ethernet and ARP

On a local network the cards recognize each other by a number of 48 bits. We know the IP address of who we are looking for. Someone has to know the match: we ask everybody, *who has 10.0.2.2?*, and the one concerned answers. This is ARP.

The answers are kept in a table. While waiting for one, the packets for that address stay in a queue, a short one: if it fills up, the oldest goes.

## IP

IP brings packets from one network to another. Butos does only the part of an end point, not of a router: what isn't for it is dropped.

To send, it must decide *where*. If the destination is on the same network, the packet goes directly; otherwise to the *gateway*, which will take care of it. The general rule is the *routing table*, where the most specific entry wins:

```c [src/net/ip.c]
        if (path->ifp == NULL || ntohl(r->mask) > best) {
            best = ntohl(r->mask);
            path->ifp = r->ifp;
            path->nexthop = r->gw ? r->gw : dst;
            path->broadcast = 0;
        }
```

IP also knows how to cut a packet that is too large and put it together again at the other end. And it checks a sum of the header, to discard what was damaged on the way.

## A packet inside the other

Each layer adds its header *before* the data. Copying everything at each layer would be a waste. The buffer of a packet, `struct pbuf`, is created with 128 bytes free at the start; to add a header is to move a pointer back. On reception, the same pointer moves forward.

```text
sending:    [ free ........... | data ]
TCP:        [ free ..... | TCP | data ]
IP:         [ free . | IP | TCP | data ]
Ethernet:   [ Eth | IP | TCP | data ]
```

## Talking to yourself

`127.0.0.1` is this machine. The packet goes down to IP and comes back up, without a card. There is a trap: if the reception were called directly by the transmission, a TCP segment would generate an acknowledgment, which would generate data, one function inside another, until the stack is over. So packets for ourselves go into a queue, and it is emptied when no one is in the middle of something.

The whole network stack runs with interrupts disabled. It is the simplest form of lock on a machine with one processor, and the packets are small. A system with more processors would need something else entirely.

## Getting an address

At boot, `dhcpc` asks the network for an address, a gateway and a name server. It's an ordinary program, not a part of the kernel. It uses a socket like the others and then configures the interface with `ioctl`.

## Try it

```sh
ifconfig; route
ping -c 3 10.0.2.2; cat /proc/net/arp
ifconfig lo netem 30 0; ping -c 10 127.0.0.1; ifconfig lo netem 0 0
```

The last line is a tool for tests: it makes the interface lose 30% of the packets on purpose. About half of the pings fail, since the question or the answer may be the one that is lost. It will be useful in the [next chapter](tcp).

## Sources

`src/drivers/e1000.c`, `src/net/ether.c`, `src/net/ip.c`, `src/net/pbuf.h`, `src/net/net.h`, `userland/net/dhcpc/dhcpc.c`
