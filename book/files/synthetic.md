# Files that aren't on a disk

"In Unix everything is a file" isn't quite true, but the idea goes a long way. If something can be read like a file, then `cat`, `grep` and the shell already know how to use it. Butos has three file systems without a disk, and a kind of file without a file system.

## /tmp: tmpfs

Files in memory. The data is in page frames, one pointer each; directories are lists. At shutdown everything vanishes, which is what you expect from `/tmp`.

It has a nice side effect. Since its data is already in frames, a file in tmpfs can be mapped by several processes with no copies at all: `mmap` gives them [those same frames](../memory/cow-and-mmap). Programs that want shared memory with a name use a file here.

## /dev: devfs

Devices. When you open `/dev/null` you get an open file whose `write` does nothing and says that all went well. The names are created by the kernel, according to what it found: with no video card there is no `/dev/fb0`.

| | |
|---|---|
| `null`, `zero`, `full` | swallow everything; endless zeros; always "disk full" |
| `random`, `urandom` | random numbers, good for keys |
| `tty`, `console`, `ttyS0`, `ptmx`, `pts/` | [terminals](../devices/terminals) |
| `fb0`, `input/` | [screen](../devices/framebuffer), [keyboard and mouse](../devices/input) |
| `hda`, `hda1`, ... | disks and partitions |

The random numbers deserve a word. A computer is predictable, and cryptographic keys must not be. The kernel collects what it can't predict itself: the exact time of interrupts, small variations in the time of its own instructions, the generator of the processor if there is one. It mixes everything into a key for a cipher, ChaCha20, whose output is what you read.

## /proc: procfs

The state of the kernel, as text. There is a directory for each process, with files such as `status`, `stat`, `cmdline`, and the open files in `fd/`. Then the global ones: `meminfo`, `mounts`, `net/tcp`, `usb`.

Nothing is stored. The text is composed when the file is opened, so that whoever reads it in several pieces sees a coherent picture.

In this way `ps`, `free` and the task manager of the desktop need no system call of their own: they read files. The formats are those of Linux, for the programs that expect them.

The links in `/proc/<pid>/fd` are special. They look like symbolic links, but if a file was deleted the text of the link leads nowhere, while opening it works. The kernel doesn't follow the text: it goes directly to the vnode. It is the `follow` operation, which only procfs has.

## Pipes

`ls | wc -l`: what one writes, the other reads. A pipe is a buffer of 64 KiB with two open files, one for each end. It has no name.

All its character is in what happens at the limits:

- reading from an **empty** pipe waits;
- writing to a **full** one waits. So a fast program slows down to the pace of the next one, and `cat enormous | more` doesn't fill the memory;
- reading when **nobody can write** anymore returns 0, end of file;
- writing when **nobody can read** anymore sends the signal `SIGPIPE`.

```c [src/fs/pipe.c]
        if (p->readers == 0) {
            signal_send(current, SIGPIPE);
            return done ? (ssize_t) done : -EPIPE;
        }
```

The last one is why `yes | head -1` ends. `yes` would write for ever and doesn't check for errors: when `head` has gone, the signal stops it.

The third explains a classic bug. If a process forgets to close its copy of the writing end, the reader waits for ever, because somebody *could* still write.

## Try it

```sh
ls /proc/self/; cat /proc/self/status
head -c 16 /dev/urandom | od -t x1
echo x > /dev/full; echo "status $?"
yes | head -1
```

## Sources

`src/fs/tmpfs.c`, `src/fs/devfs.c`, `src/fs/procfs.c`, `src/fs/pipe.c`, `src/libs/random.c`
