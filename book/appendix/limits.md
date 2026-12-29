# Known limits

What butos doesn't do, in one place. Some are choices, others are work not done yet.

## Machine

- **One processor**, 32 bits, BIOS boot. No UEFI, no 64-bit version.
- **768 MiB of memory** at most: what is beyond isn't used.
- Tried in QEMU and, so far, on one real computer, an old ThinkPad. The drivers cover the hardware that QEMU emulates.
- No sound, no SATA in native mode (AHCI), no wireless, no power management beyond turning off.

## Kernel

- Not preemptible: a long system call makes the others wait.
- The disk is read by waiting actively, without giving up the processor.
- Sleeping times have a resolution of 10 ms.
- No swap. When memory is over, programs are ended.
- Data pages can be executed; addresses aren't random.
- No limits on the resources of a user.
- At most 256 open files for each process.

## Files

- ext2 without a journal: after a power cut there may be lost blocks, to be repaired from outside with `e2fsck`.
- Files up to 2 GiB.
- Directories are searched linearly.

## Network

- IPv4 only.
- TCP without window scaling and SACK: slow on fast and distant connections.
- Certificates revoked by their authority are accepted.
- `telnetd` sends everything in clear text. There is no SSH.

## Programs

- The compiler inside the system makes static programs only, almost without optimizations.
- One language for messages at a time, among English and those included when the ports are built (Italian).
- The libraries of the desktop are of the GTK 2 generation and no longer receive security corrections.

## Security

Butos is made to study how a system works. It has users, permissions, passwords and checks, and tests that try to get around them; it has never had an external review. Don't put it on the Internet, and don't keep anything in it that you would mind losing.

The technical documents of each component have more details: see the directory `doc/` of the repository, starting from `doc/design.md`.
