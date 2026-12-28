# The Xfce desktop

A desktop isn't a program. It's a dozen of them, which agree on who does what. Xfce is one of the lightest among the complete ones, and version 4.12 is the last built on GTK 2, smaller and with fewer needs than its successor.

<Shot src="xfce.png" alt="The Xfce desktop with the panel, the icons and an open terminal">Xfce 4.12 on butos.</Shot>

## Who does what

| Program | Job |
|---|---|
| `xfce4-session` | starts the others, remembers what was open |
| `xfwm4` | windows: borders, moving, workspaces, shadows |
| `xfce4-panel` | the bar: menu, list of windows, clock |
| `xfdesktop` | background and icons |
| `xfsettingsd` | applies the settings: theme, font, keyboard |
| `thunar` | files |

If one of them crashes, the others go on. Between them they talk through *D-Bus*, a daemon that carries messages: "this setting has changed", "open this folder". The settings are kept by one more daemon, `xfconfd`. When you change theme, all the open programs change at once, because they receive the message.

## The chain behind a button

Under a program of the desktop there is a stack of libraries, and it helps to know what each one is for:

- **GLib**: lists, strings, the event loop. What the C library doesn't have;
- **Cairo**: draws lines, curves and images;
- **FreeType**, **HarfBuzz**, **Pango**: from a font file to a shape, from a character to the right shape, from a text to lines;
- **GTK**: buttons, menus, windows;
- **libxfce4ui** and others: what the programs of Xfce have in common.

At the end of all this, a rectangle of pixels for the [server](x11).

## Applications

<Shot src="netsurf.png" alt="The NetSurf browser showing a web page">NetSurf, the browser: HTML, CSS and HTTPS, hardly any JavaScript.</Shot>

There are a browser (NetSurf), a mail client (Sylpheed), a text editor (Mousepad), an image viewer (Ristretto), an archive manager (Xarchiver), a calendar, a calculator, a task manager. The page above went through each part of this book: DNS, TCP, TLS, file system, dynamic linker, shared memory, frame buffer.

<Shot src="thunar.png" alt="Thunar, the file manager, showing the root of the file system">Thunar. If a file is created from the shell, it appears here by itself.</Shot>

That last thing uses `inotify`. A program asks the kernel to be told about a directory, and gets a descriptor to read from; every operation of the [VFS](../files/vfs) that changes something leaves an event there. Without it, the file manager would have to read the directory again every second.

<Shot src="mousepad.png" alt="Mousepad with a C source file open">Mousepad, with the same file that the console compiled. It warns that you are root.</Shot>

Not everything here comes from outside. The [editor of the console](../devices/terminals) has a version in a window, `gtexted`: about a thousand lines on top of GTK, while the code that colors C, shell and assembly is the same file in both. Each can open a terminal below the text. The console version had to bring its own: a [pseudo terminal](../devices/terminals) with a shell at one end and a small emulator at the other.

<Shot src="gtexted.png" alt="gtexted, the editor of butos in a window, with a C source file above and a terminal below">`gtexted`, the editor of butos in a window: the program above, compiled and run below.</Shot>

## Is it usable?

On the emulator, on a recent computer: yes, without hurry. If moving windows is slow, turn the compositor off. What is really missing are things that need drivers (sound, USB sticks) or that need a modern browser: a large part of today's web is made of JavaScript.

And there is the matter of age. GTK 2 and the programs built on it no longer receive corrections. For a system to study it's fine; it isn't the place for your bank account.

## The point

The authors of these programs didn't have butos in mind. They wrote for an interface, POSIX and a few conventions of Linux, and whoever implements the interface gets the programs. It's the same reason why this book began with 512 bytes loaded by the BIOS: every layer only knows the one below, and doesn't ask how it is made.

## Try it

After `make xfce` on the host:

```sh
startxfce4
```

Open a terminal and Thunar on the same folder, side by side, and try `touch new; mkdir dir; rm new`.

As root the screen can't be locked, and in general a desktop as root is a bad idea. For an ordinary user: `adduser tina; usermod -a -G video,input tina`.

## Sources

`ports/recipes/xfce/recipe`, `doc/xfce.md`, `src/fs/inotify.c`
