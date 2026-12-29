# X Window System

    make            # the system
    make xorg       # downloads and builds X, once; then it is in every image
    make run

and in butos, on the console:

    startx

(or `startxfce4`, for a whole desktop: `doc/xfce.md`), which starts the server and the session of `~/.xinitrc`, or of `/etc/X11/xinitrc`: the
`twm` window manager, `xterm`, `xclock` and `xeyes`. Leave with "Exit" in the menu of twm
(left button on the background) or with Ctrl+Alt+Backspace. In QEMU, Ctrl+Alt+G gives
the mouse back to the host.

A user other than root must be in the groups `video` (`/dev/fb0`) and `input`
(`/dev/input/event*`), and logged in on the console:

    usermod -a -G video,input tina

Whoever is in `input` can read every key typed on the machine.

## The server

`Xfbdev`, from the kdrive servers of xorg-server 1.19.7 (the last ones with it): a single
program without modules, which draws in memory with the processor and copies what
changed to `/dev/fb0`; if the card can fetch it by itself (the shadow of `doc/video.md`), the
server doesn't wait for the copy. It works on every card the kernel has a frame buffer for
(`doc/video.md`). It starts at the resolution of the console.

* Another resolution while it runs: `xrandr` lists them, `xrandr -s 1280x720` or the display settings of
  Xfce change it (`0001-butos.patch`: RandR with the modes of the kernel). Only those with the depth the
  server has started with; the console keeps the last one when the server ends. The refresh rate shown is
  that of the mode at the start.

* `ports/recipes/xorg-server/butos.c` is the part about the system: it puts the console in
  graphics mode and back, and picks keyboard and mouse.
* Input comes from `/dev/input/keyboard` and `mouse` (`doc/input.md`), so from USB devices
  too, also when they are plugged in while it runs. Tablets move the pointer where they
  are (`0001-butos.patch`: kdrive ignored them). They are taken with
  `EVIOCGRAB` so that the console does not see it.
* The keyboard layout is the one of the console (`KDGETKEYMAP`), looked up in
  xkeyboard-config by `xkbcomp`, which the server runs at its start. `setxkbmap` changes it.
* `fb` can't draw on 24 bits per pixel, so on cards that only have those (the VESA BIOS of
  cirrus) the server works with 32 and converts (`0001-butos.patch`).
* No TCP (`-nolisten tcp`): programs connect through `/tmp/.X11-unix/X0`, with the cookie
  that `startx` writes in `~/.Xauthority`.

MIT-SHM works, also with shared pixmaps. No drawing by the card and no OpenGL.

Messages like "Ungrabbing evdev ... failed" when it ends and "Could not resolve keysym"
when it starts are harmless.

## Fonts

The server has bitmap fonts only, compiled on the host from their sources into
`/usr/share/fonts/misc`: "fixed" in many sizes and the cursors. GTK programs draw outline
fonts themselves (FreeType, fontconfig: `/usr/share/fonts`, DejaVu).
