# Init, users and permissions

The kernel starts one program, `/sbin/init`, and gives it number 1. All the others descend from it. This chapter follows what happens between the last line printed by the kernel and the moment when you can type a command, and who decides what you can do.

## Process 1

`init` is short:

1. opens the console, so that its children have somewhere to write;
2. runs `/etc/rc`, a shell script: network address, temporary directories;
3. starts `/bin/login` on the console, and when it ends, starts it again. For ever.

It also has a job that nobody else can do: it adopts the processes whose parent is dead, and collects their [exit status](../processes/scheduler). If process 1 ended, the kernel would stop: there would be nobody left to start anything.

`poweroff` is a request to `init`, which gets a signal. It asks everyone to end, waits a couple of seconds, kills who is left, has the disk caches written, and calls the kernel.

## Who are you

For the kernel, a user is a number. The names are in a text file, `/etc/passwd`, that the kernel never reads. Number 0 is `root`, and for it no check applies.

`login` runs as root. It asks for name and password, checks, and then gives up being root:

```text
setgid(group); initgroups(name, group); setuid(user); exec(shell)
```

The order is important: after `setuid` it no longer has the right to change the groups. From there on, all the processes started by that shell have that number, by inheritance. There is no way back.

## Passwords

`/etc/shadow` doesn't contain the passwords but their *hash*, the result of a function that can't be inverted. To check a password you compute it again and compare. The function is slow on purpose: 5,000 rounds of SHA-512, so that trying a dictionary of words takes time. Next to it there is a random *salt*, different for everyone, so that two equal passwords have different hashes.

## Becoming root for a moment

An ordinary user must be able to change their password, which is in a file only root can touch. The Unix solution is a bit in the permissions, *set-user-ID*: whoever runs that program, the process takes the identity of the program's owner.

```text [scripts/perms.table]
# Programs that need to be root whoever runs them
4755 root root /bin/su
4755 root root /usr/bin/sudo
4755 root root /usr/bin/passwd
4755 root root /bin/ping
```

It's powerful and dangerous. These programs are started by someone who may be hostile, who chooses their arguments, their environment, their open files. What if it is started with descriptor 2 closed? The first file it opens becomes number 2, and an error message would be written inside it. That file could be `/etc/shadow`. So the library, for these programs, first makes sure that 0, 1 and 2 are open.

For this reason they are few, and those that can drop the privileges do so immediately: `ping` opens its socket and goes back to being an ordinary user.

## The check

At the end it all comes down to this function, that the [VFS](../files/vfs) calls before every operation:

```c [src/fs/vfs.c]
    if (c->euid == 0)
        return (mask & X_OK) && !S_ISDIR(vp->mode) && !(vp->mode & 0111) ? -EACCES : 0;
    if (c->euid == vp->uid)
        bits >>= 6;
    else if (in_group(vp->gid))
        bits >>= 3;

    return (bits & (mode_t) mask) == (mode_t) mask ? 0 : -EACCES;
```

Notice the `else`. If you are the owner, only the bits of the owner count, even if those of the group would give you more. A file with mode `0077` can be read by anyone but its owner.

## Limits

Root is all or nothing: there are no finer privileges, as in Linux. There are no quotas nor limits on resources: a user can fill the memory or create processes until the system gets stuck. And nothing on the disk is encrypted: who has the image has everything.

## Try it

```sh
adduser tina
su - tina
id; cat /etc/shadow; ls -l /etc/shadow /bin/su
exit
```

## Sources

`userland/init/init.c`, `rootfs/etc/rc`, `userland/auth/login/login.c`, `src/proc/cred.c`, `doc/users.md`
