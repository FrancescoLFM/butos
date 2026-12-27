# Sockets, names and TLS

The network stack is in the kernel; the programs are outside. Between them there is the *socket*, an open file with some more functions. Berkeley invented it in 1983, and nobody has replaced it.

## A socket is a file

`socket()` returns a file descriptor. Once connected, `read` and `write` work as on any file: the shell can redirect to it, a child inherits it. `telnetd` is almost only this: it accepts a connection and starts `login`.

Inside, as elsewhere in the kernel, there is a table of functions, one for each protocol. The common part takes care of what is the same for all: options, timeouts, waiting.

```c [src/net/socket.h]
struct socket {
    int domain, type, protocol;
    const struct sock_ops *ops;
    void *pcb;
    struct file *file;          /* open file it is behind, NULL before accept */
    int err;                    /* pending asynchronous error (positive errno) */
```

The error field tells something about networks: errors arrive late. A `write` that succeeds only says that the data has been taken in charge. If the other side vanishes, you find out at the *next* call.

## Waiting for many

A server has a hundred connections, and doesn't know which one will speak first. `read` on one of them would block it. `poll` takes a list of descriptors and returns when at least one is ready.

In butos all those who are in `poll` sleep on the same queue. When anything changes anywhere, everyone wakes up, looks at their own files, and goes back to sleep if there is nothing. It is wasteful, with many processes. With the few dozen of a desktop you don't notice it.

## Local sockets

Two programs on the same machine can use a socket without a network: `AF_UNIX`. The address is a path, such as `/tmp/.X11-unix/X0`, where the X server listens. The bytes go from one buffer to the other, without headers or acknowledgments.

They can do something more: send an *open file*. A process writes a descriptor in the message, the other receives one of its own on the same file. It is how a privileged program can open something and hand it to one that couldn't.

This creates a curious problem. A socket can be sent through another socket, even through itself. If then everybody closes everything, there remain sockets that nobody can reach but that keep each other alive. Counting references isn't enough: the kernel has to look for the cycles, starting from the files really open and marking what they lead to. There is a small garbage collector in `src/net/unix.c`.

## Names

Networks work with numbers; people with names. Looking up `example.com` is the job of the C library, not of the kernel. `getaddrinfo` looks in `/etc/hosts`, then sends a question by UDP to the server written in `/etc/resolv.conf`. The answers have a compact format in which names can point back to other names; a malicious server could make a loop of it, and the parser counts the jumps.

IPv4 only.

## Secrets

With HTTP, whoever is on the way reads and changes what they want. TLS gives three things: nobody reads, nobody alters, and at the other end there is really who we wanted.

Butos uses Mbed TLS, a library written by others: cryptography isn't the place to be original. What is ours is around it:

- **random numbers**, from the [generator of the kernel](../files/synthetic). If they were predictable, all the rest would be useless;
- **the time**: certificates have an expiry date, so the clock has to be right;
- **the list of the authorities** we trust, in `/etc/ssl/cert.pem`. It is Mozilla's;
- **refusing**. If the certificate isn't good, `wget` stops before sending anything.

What isn't checked is revocation: a certificate withdrawn by its authority before the expiry is still accepted.

## Try it

```sh
host example.com
wget -O - http://example.com/ | head -5
wget -O /dev/null https://example.com/; echo "status $?"
ls -l /proc/self/fd < /dev/null | cat
```

In the last line, `pipe:` is an open file without a name; a socket looks the same.

A web server, reachable from your computer: start butos with `make run FWD="tcp:127.0.0.1:8080-:80"`, then type `httpd` as root and open `http://127.0.0.1:8080/`.

## Sources

`src/net/socket.c`, `src/net/socket.h`, `src/net/unix.c`, `userland/libc/src/net/resolv.c`, `userland/net/wget/tls.c`, `doc/tls.md`
