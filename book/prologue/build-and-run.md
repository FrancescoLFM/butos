# Building and running it

Butos is compiled on another system and runs in QEMU, an emulator of a whole PC. Nothing is installed on your machine and nothing needs administrator rights: the result is one file, the image of a disk.

## What you need

On macOS, with [Homebrew](https://brew.sh):

```sh
brew install i686-elf-gcc qemu gdb dosfstools
```

On Linux: GCC able to make 32-bit programs (the package is called `gcc-multilib` or `lib32-glibc`), `qemu-system-x86_64`, Python 3, and `dosfstools` for the tests.

On Linux the compiler of the system is used; on macOS, which has no compiler for ELF programs, the `i686-elf-` cross compiler. The choice is made in `toolchain.mk`.

## Building

```sh
git clone -b dev https://github.com/FrancescoLFM/butos
cd butos
make
```

`make` builds the boot loader, the kernel, the C library, all the programs and the compiler. It installs them in a directory, `build/sysroot`, laid out like the root of the system, and turns it into an ext2 partition inside `qemu/vhdd.img`.

::: warning
Every `make` writes the whole disk image again. What you had saved inside butos is lost.
:::

## Running

```sh
make run
```

A window opens with the console of butos; the same console is also in the terminal where you typed the command, through an emulated serial port. Log in as `root`: there is no password until you set one with `passwd`.

Some things to start with:

```sh
ls -l /bin                  # the commands
ps -ef                      # what is running
cat /proc/meminfo           # memory, as the kernel sees it
texted hello.c              # the editor: Ctrl+S saves, Ctrl+Q quits
cc -o hello hello.c && ./hello
poweroff
```

<Shot src="compile.png" alt="The console of butos: a C program is printed, compiled with cc and run">A C program compiled and run inside butos.</Shot>

Options are given to `make run` as variables:

| Command | Effect |
|---|---|
| `make run FWD="tcp:127.0.0.1:8080-:80"` | port 8080 of your machine reaches port 80 of butos |
| `make run USB=xhci` | keyboard and mouse are USB devices |
| `make run VGA=cirrus` | another video card |
| `make vnc` | the screen on a VNC server instead of a window |

## With the desktop

```sh
make xfce                   # once, after make
make run
```

The first command downloads about 125 packages and compiles them. It takes around a quarter of an hour on a fast machine, 2.5 GB of disk, and some more tools on your side (`doc/xfce.md` lists them). From then on the desktop is part of every image; `startxfce4` starts it.

## If it doesn't work

`make test` starts the system without a window, runs more than 150 test programs in it, twice, and checks the disk afterwards. If that passes, the build is good. The appendix on [debugging and testing](../appendix/debugging) tells more.
