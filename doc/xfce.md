# The Xfce desktop

    make            # the system
    make xfce       # downloads and builds Xfce and all it needs, once; then it is in every image
    make run

and in butos, on the console:

    startxfce4

Xfce 4.12, on GTK 2 and the X server of `doc/xorg.md`: window manager with shadows and
workspaces (`xfwm4`), panels, desktop with icons, file manager (Thunar), terminal
(`xfce4-terminal`), search of applications, settings, sessions. "Esci" (log out) in the menu of
the panel leaves it, turns the machine off or starts it again (the last two only for root).
Whatever a user changes is in `~/.config`.

A user other than root must be in the groups `video` and `input`, as for `startx`. Do not use the
desktop as root if somebody else has access to the machine.

`make xfce` compiles about 125 packages: a quarter of an hour on a fast machine and 2.5 GB of disk. On the host it wants, besides
what butos itself takes, GLib with its tools, `pkg-config`, gettext, `xmllint` and Perl with
`XML::Parser` (macOS: `brew install glib pkgconf gettext libxml2`).

## Applications

| For | Program |
|---|---|
| web | NetSurf 3.11: HTML and CSS, HTTPS (OpenSSL), hardly any JavaScript |
| mail | Sylpheed 3.7: POP3, IMAP, SMTP, news, with TLS |
| text | Mousepad 0.4, with syntax highlighting; Texted (`gtexted`, `doc/shell.md`), the editor of butos, for C, shell and assembly |
| images | Ristretto 0.8; `tumbler` makes the thumbnails for it and for Thunar |
| archives | Xarchiver 0.5, also in the menu of Thunar: `tar`, `gzip`, `bzip2`, no zip |
| calendar | Orage 4.12 |
| others | task manager, screenshots, dictionary, notes, clipboard history (Clipman), calculator (Galculator), notifications |

On the panel can also go, with "Aggiungi nuovi elementi": system load, processor graph, network
traffic, free disk space, timer, bookmarks, output of a command, clock of Orage, notes, screenshots.

Which program opens what is in `ports/recipes/xfce/files/usr/share/applications/mimeapps.list`,
the default browser, mail reader, terminal and file manager in `etc/xdg/xfce4/helpers.rc` there;
a user changes them with "Applicazioni preferite" and "Editor dei tipi MIME".

## Locking the screen

xscreensaver starts with the desktop, blanks the screen after ten minutes and, with "Blocca schermo"
in the menu of the panel or `xflock4`, asks for the password of the user. It locks by itself only if
told to in "Screensaver" of the settings.

**It does not lock for root**: started by root it gives up its privileges and can't even open the
display. Nor does it for a user without a password. `/usr/bin/xscreensaver` is set-user-ID root
(`scripts/perms.table`) to read `/etc/shadow`, and drops it right after.

This is version 5.45, of 2020, the last with GTK 2, and says itself that it is old: it is a
protection from who passes by, not more.

## Language

`/etc/locale.conf` says `LANG=it_IT.UTF-8`; `/etc/profile` reads it. Of the translations in the
packages only the Italian ones are on the disk: `LANGUAGES="it de" ports/port rebuild <name>`
takes others. The names of days and months are in the libc
(`userland/libc/src/locale/`), which has the Italian and the English ones.

## How it fits together

`startxfce4` is `startx` with `/etc/xdg/xfce4/xinitrc` as its session, which runs
`xfce4-session` with a D-Bus daemon of its own. The recipe `ports/recipes/xfce` has nothing but
the settings: theme Butos, GNOME icons, the panels, the programs for each type of file.

## Colors

The theme is "Butos": dark, with the colors of the mascot. `ports/recipes/butos-theme/theme.py` has the palette and writes
from it all that is colored:

| what | file |
| --- | --- |
| GTK 2 programs | `/usr/share/themes/Butos/gtk-2.0/gtkrc`: Clearlooks with other colors |
| borders of the windows | `/usr/share/themes/Butos/xfwm4/` |
| notifications | `/usr/share/themes/Butos/xfce-notify-4.0/gtkrc` |
| source code in Mousepad | `/usr/share/gtksourceview-2.0/styles/butos.xml` |
| terminal | `/etc/xdg/xfce4/terminal/terminalrc` |

Source code has the same colors in `gtexted`, in Mousepad and in `texted` inside a terminal. `gtexted` keeps its own copy
of them (`userland/texted/gtk/gtexted.c`), with a second set for light themes: it looks at the background and
follows a change of theme while it runs. After changing a color, change it there too, then
`make xfce`.

The wallpaper is drawn by `art/wallpaper.py`. These are defaults: "Settings", "Appearance" and "Window Manager" still
have Clearlooks and the others, and what a user chooses goes in `~/.config`. Pages in NetSurf keep the colors of their
authors.

What the desktop asked of the system, besides the X server:

* `inotify` (`src/fs/inotify.c`): Thunar and the desktop show files as they come and go.
* `SO_PEERCRED`: D-Bus knows by it who is at the other side.
* System V shared memory (files in `/tmp`, in the libc) for the MIT-SHM extension of X.
* `iconv`, `gettext`, locales (`doc/libc.md`); C++ without exceptions nor libstdc++, for HarfBuzz
  (`butos-c++`, `doc/ports.md`).
* `/proc/stat` and the `Swap` lines of `/proc/meminfo`, for the task manager and the plugins of the panel.
* `openat` and the like with the descriptor of a directory (`src/sys/at.c` in the libc), for `tar`.
* DMA for the disk: loading 40 libraries byte by byte took seconds.

## What is missing

* Sound (mixer, music player), burning of discs, removable disks, battery and network managers:
  the drivers aren't there. The weather plugin wants libsoup, and the services that the screenshot
  program could send images to are cut out for the same reason.
* The newer versions of all these programs, which want GTK 3.
* A modern browser: pages that are made by JavaScript don't show in NetSurf.
* The system bus of D-Bus: Orage complains of it, to no effect. The `CRITICAL` lines printed at the
  start are harmless too.
* A graphical login: the desktop starts from the console.
* Change of resolution while X runs: `fbset` before `startxfce4`.
* Acceleration: all is drawn by the processor. If moving windows is slow, turn the compositor
  off in "Regolazioni del gestore delle finestre".
