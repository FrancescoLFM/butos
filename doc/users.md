# Users, groups and permissions

## In short

The image has one administrator, `root`, **without a password**. Root (like any account
without one) gets in only at the machine itself: the console and `ttyS0`
(`/etc/securetty`). The first things to do:

```
passwd                  # a password for root
adduser mario           # a user: asks the password, makes /home/mario
adduser mario wheel     # who may use sudo
```

`make` builds a new image every time: accounts live in `qemu/vhdd.img`, so `make run` keeps
them and `make` starts again. To have them in every image, add them to `rootfs/etc/`
(`passwd`, `group`, `shadow`; `openssl passwd -6` makes the hash).

| Command | What it does |
|---|---|
| `login` | started by init on the console and by `telnetd` |
| `su [-] [-c cmd] [-s shell] [user]` | become another user, with their password |
| `sudo [-nS] [-u user] [-s\|-i] [NAME=v] cmd`, `-l -v -k` | run a command as another user, with one's own password |
| `visudo [-c]` | edit (check) `/etc/sudoers` |
| `passwd [-d\|-l\|-u\|-S] [user]`, `chpasswd [-e]` | passwords |
| `adduser addgroup deluser delgroup` | accounts, as in busybox |
| `useradd usermod userdel groupadd groupmod groupdel` | the same, for scripts |
| `id`, `whoami`, `logname`, `chown`, `chgrp`, `chmod` | |

Logins, `su`, `sudo` and changes to accounts are written in `/var/log/auth.log`.

## Files

* `/etc/passwd`, `/etc/group`: as everywhere. Damaged or too long lines (511 bytes, 1023 for
  groups) are skipped, never read as something else.
* `/etc/shadow` (0600): SHA-512 hashes with 16 random characters of salt (`$6$`; `$5$` is
  understood too). An empty hash is no password, `!` in front of one is a lock.
* `/etc/securetty`: terminals where root, and accounts without a password, may log in.
* `/etc/issue` (before the login; `\n \l \s \r \m`), `/etc/motd` (after it, unless
  `~/.hushlogin` exists), `/etc/nologin` (if it exists only root gets in),
  `/etc/skel` (copied into new homes), `/etc/shells`.

The account tools lock the database (`lckpwdf`, `/run/passwd.lock`), write a new file and
rename it over the old one. They are one program, `/usr/sbin/accounts`, behind `#!` scripts.
Accounts without a password can't be reached with `su`, nor use `sudo`.

## /etc/sudoers

```
Defaults timestamp_timeout=15, passwd_tries=3, secure_path="/bin:/usr/bin", env_keep+="NAME"
WHO[, WHO] HOST = [(USER[, USER])] [NOPASSWD:] [!]COMMAND[, COMMAND]
```

`WHO` is a user, `%group`, `#uid` or `ALL`; `HOST` the name of the machine or `ALL`; without
`(USER)` only root. A command is an absolute path (with `*?[]`), a directory (`/usr/bin/`), or `ALL`; followed
by arguments only those are allowed (`""`: none). The last rule that matches wins. No
aliases, includes, `sudoedit`, nor groups to run as (accepted in `(ALL:ALL)` and ignored). With anything
wrong in the file, or if others could write it, sudo does nothing.

Forbidding single commands to who has `ALL` (`ALL, !/bin/sh`) stops nobody: a copy of the
program has another name.

A password is good for 15 minutes in the same session of the same terminal (`/run/sudo`).
The command gets a new environment: `PATH`, `HOME`, `SHELL`, `USER`, `LOGNAME`, `TERM`,
`SUDO_*` and what `env_keep` lists.

## Permissions

Classic Unix: owner, group and others; set-user-ID and set-group-ID programs; the sticky bit of
`/tmp`; set-group-ID directories. Effective uid 0 passes every check (but needs an execute
bit to run a file). Also:

* writing to a file by someone other than root clears its set-id bits, changing its owner always does;
* a symbolic link in a sticky directory that everybody writes is followed only by its owner, or
  if it belongs to the owner of the directory; hard links only to one's own files, or to those one can
  read and write;
* `/tmp` and `/run` are mounted `nosuid`; `#!` scripts never get set-id privileges;
* `/bin/sh` started with different real and effective ids goes back to the real ones;
* only root: `mount`, `reboot`, `sethostname`, setting the clock, raw sockets, ports
  below 1024, network configuration, disks, taking a terminal from another session.

`httpd` opens its port and becomes `www`; `ping` (set-user-ID) drops root after opening its socket.

### On disk

The root filesystem is ext2, which has all this. `make` gives the files their owners and modes:
0755 for what is executable on the host, else 0644, and the exceptions of
`scripts/perms.table`. `scripts/mkext2.py -l` lists them (doc/ext2.md).

### On FAT32

FAT has no owners. Butos writes mode, uid and gid in the 37 bits of the *creation time* of the
directory entry, with a mark that no real time has (`src/fs/fat32/fat32.h`). They follow the file
when it's renamed, `fsck.fat` has nothing to say, other systems see an odd creation date.

* Ids go from 0 to 4094, plus 65534 (`nobody`); others give `EOVERFLOW`.
* Files put in the image from outside (`mcopy`, a mounted disk) have no mark: they belong to root,
  0755, or 0555 if read-only. **A `/etc/shadow` copied that way is readable by everybody**
  until `chmod 600 /etc/shadow`.
* The root directory has no entry: always root's, 0755.

Whoever has the image has everything in it: nothing is encrypted.

## Security notes

* `telnetd` sends passwords in clear text. Forward its port only from `127.0.0.1`.
* There are no capabilities, resource limits, password aging or PAM; the ages in
  `/etc/shadow` are kept but not enforced.

## Code

`src/proc/cred.c` (ids), `src/fs/vfs.c` (`vfs_permission` and the checks of each operation),
`src/fs/namei.c` (search and links), `userland/libc/src/{crypt,pwd}/`, `userland/auth/` (programs, shared part
in `lib/`), tests in `tests/auth/`.
