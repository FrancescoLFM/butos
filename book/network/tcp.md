# TCP

IP delivers packets when it can. Programs want a pipe: the bytes that go in at one end come out at the other, all of them, in order. TCP builds the second thing on top of the first, and does it without anyone knowing how the network in between is made. It is the longest file of the network stack, about 1,600 lines.

## Numbers instead of promises

The idea is that every byte has a number, the *sequence number*. A segment says "these are the bytes from 1000 to 2459". The receiver answers with an *acknowledgment*: "I have everything up to 2460". What isn't acknowledged within a certain time is sent again. What arrives twice is recognized by its number and dropped. What arrives early is kept aside until the gap is filled.

The numbers begin at a random value and, being 32 bits, after 4 GiB they start again from 0. So comparing them isn't trivial: is 5 before or after 4 billion?

```c [src/net/tcp.c]
#define SEQ_LT(a, b)    ((int32_t) ((a) - (b)) < 0)
#define SEQ_LEQ(a, b)   ((int32_t) ((a) - (b)) <= 0)
#define SEQ_GT(a, b)    SEQ_LT(b, a)
#define SEQ_GEQ(a, b)   SEQ_LEQ(b, a)
```

The difference is taken as a signed number: the shorter way around the circle decides.

## Opening and closing

Both sides must learn the other's initial number. It takes three segments: SYN ("I start from X"), SYN+ACK ("I have X, I start from Y"), ACK ("I have Y").

Closing is worse, because each direction closes on its own, and because the last acknowledgment can be lost with nobody to notice. Who closed first stays for a minute in the state `TIME_WAIT`, to answer again if necessary. That is why a server that is restarted sometimes finds its port "in use".

For the same reason in the kernel a connection isn't the property of a socket. When a program exits, its last data still has to be delivered: `struct tcpcb` goes on without it.

## How long to wait

After how long is a segment lost? On a local network a millisecond is a lot; via satellite, half a second is normal. TCP measures: it notes the time of a segment and of its acknowledgment, and keeps the average and how much it varies.

```c [src/net/tcp.c]
    tp->rto = (uint32_t) MIN(MAX((tp->srtt >> 3) + tp->rttvar, RTO_MIN), RTO_MAX);
```

Average plus a multiple of the variation. A regular network gets a tight timeout, an irregular one a more patient one. If the timer fires, the next wait is doubled.

There is a faster sign. If a segment is missing and the following ones arrive, the receiver keeps repeating the same acknowledgment. At the third repetition the sender understands, and sends the missing one again without waiting for the timer (*fast retransmit*).

## Not too fast

Two limits decide how much can be sent before having an answer.

The **window** belongs to the receiver: "I have room for so many bytes". It protects a slow program from a fast one. If it goes to zero the sender stops, and every now and then sends a probe, in case the news of its reopening was lost.

The **congestion window** belongs to the network, which can't say anything. The sender guesses. It starts with ten segments, doubles at each round trip, then goes on slowly. A lost segment means that some router is full: the window is halved, and the climb starts again. In 1986 the Internet collapsed because nobody did this. The algorithm is called NewReno, and it is a rule of courtesy that everybody follows.

## Small segments

Typing in a remote shell sends one byte at a time, each with 40 bytes of headers. *Nagle's algorithm* waits: if something is still unacknowledged, small pieces are gathered. Programs in a hurry can turn it off (`TCP_NODELAY`).

## What is missing

The window field has 16 bits: 64 KiB at most, unless both sides agree on a multiplier, which butos doesn't do. On a fast and distant connection this limits the speed: with 100 ms of round trip, 640 KB per second. Selective acknowledgments (SACK) are missing as well; when many segments are lost at once, recovery is slower.

## Try it

Let's transfer a file over a network that loses 10% of the packets:

```sh
head -c 1000000 /dev/urandom > /tmp/a; cksum < /tmp/a
ifconfig lo netem 10 0
cp /tmp/a /var/www/a; httpd
time wget -q -O /tmp/b http://127.0.0.1/a; cksum < /tmp/b
cat /proc/net/tcp
ifconfig lo netem 0 0; rm /var/www/a
```

The sums are the same. In the list of the connections there is the one just closed, in `TIME_WAIT`. Try again with other percentages, and look at the time.

## Sources

`src/net/tcp.c`, `src/net/ring.c`, `src/proc/timer.c`
