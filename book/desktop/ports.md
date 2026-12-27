# Porting other people's software

Until here, almost everything in this book was written for butos. A desktop isn't: Xfce, with what it needs, is thirty years of work of a great many people. Nobody writes that again. You have to make it compile.

## The recipe

`ports/port` downloads a package, checks it, applies patches, compiles it and puts the result aside for the image. For each package there is a small shell file. This is all it takes for `xterm`:

```sh [ports/recipes/xterm/recipe]
version=390
url=https://invisible-island.net/archives/xterm/xterm-$version.tgz
sha256=75117c3cc5174a09c425ef106e69404d72f5ef05e03a5da00aaf15792d6f9c0f
deps="libXaw ncurses"
```

There are about 125 packages, and most recipes are this long. The patches are 6, for less than 400 lines altogether. This is the reward for having followed the interfaces of others instead of inventing new ones.

The sources aren't in the repository: they are downloaded, and the SHA-256 says that they are exactly those.

## Compiling for another machine

The compiler runs on macOS or Linux, the programs will run on butos. It is called *cross compiling*, and many projects aren't quite ready for it.

Unix packages begin with `configure`, a script that explores the system: is there this function? how large is a pointer? It does it by compiling small programs, and at times by running them. Here they can't be run, and the script has to guess. The recipe corrects the wrong guesses.

Then some packages compile a tool and *use it* to generate the rest of the sources. The tool must be made for the host, everything else for butos. The recipe tells which is which.

For all of this `ports/port` prepares a fake compiler, `butos-cc`, a script around GCC that behaves like the one of a normal Unix: it finds the headers, links the library, knows how to make a shared library.

## "Which system are you?"

Programs ask it, with `#ifdef __linux__` and similar, and butos isn't any of the names they know. There are three ways out:

- **change the program**, with a patch that adds `__butos__` to the list;
- **lie**, defining `__linux__`, when the program wants something that butos does in the same way, like reading `/proc`;
- **add what is missing to the system**. Always the best, when it makes sense: it's useful to the next one too.

## What the desktop asked for

Some of what is described in the previous parts exists because a port needed it:

| Who | What |
|---|---|
| X server | `/dev/fb0`, `/dev/input`, `mmap` of devices |
| GLib | threads, futexes |
| GTK | shared libraries, `dlopen` for themes and image formats |
| D-Bus | knowing who is at the other end of a socket |
| Thunar | `inotify`: being told when a directory changes |
| all of them | symbolic links, which FAT32 doesn't have: hence ext2 |

And speed. A program of the desktop loads 40 libraries, and reading them two bytes at a time took seconds. [DMA](../files/disk-and-cache) was written for this.

## Whose bug is it?

When a program that works everywhere else fails here, the first suspect is the system. The program has been tried for decades, on many machines; our side, with that program, never. A test suite checks what you have thought of; other people's programs check the rest.

## Try it

On the host:

```sh
cat ports/recipes/xclock/recipe
ports/port build xclock     # with everything it needs
```

## Sources

`ports/port`, `ports/recipes/xorg-server/recipe`, `doc/ports.md`
