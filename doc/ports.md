# Third party software

`ports/port` downloads, patches, cross-compiles and installs programs and libraries
written for Unix. Its first lines describe the format of a recipe, a piece of shell in
`ports/recipes/<name>/recipe`.

    ports/port build xterm        # with everything it needs
    ports/port rebuild libX11     # from scratch; what uses it is not rebuilt
    ports/port clean              # forgets what was built, keeps the downloads

Builds go on in `ports/build/work/<name>/`, with the log in `<name>.log` next to it. What a
recipe ships ends up in `ports/build/image/`, which `make` copies into every disk image.
Archives are kept in `ports/distfiles/` and checked against the SHA-256 of the recipe.
Neither directory is in git.

(`ports/mbedtls` is older and separate: its sources are in the repository, for `wget`.)

## The compiler

`ports/build/bin/butos-cc` is the cross compiler with the libc, the start files and the
linker script of butos: what a `configure` expects of `cc`. It defines `__butos__` and
`__unix__`, not `__linux__`. It makes programs that use shared libraries, or static ones with
`-static`, and libraries with `-shared`. `configure` is told `--host=i686-pc-gnu`: it never
runs what it compiles, and libtool makes shared libraries as on any GNU system.
`butos-pkg-config` only finds the ports.

`butos-c++` is for C++ without the standard library, exceptions and RTTI: enough for HarfBuzz,
the only one so far.

Some builds run programs they have just built, or that come with a library (`gdk-pixbuf-csource`,
`glib-genmarshal`...). They must be of this machine: recipes compile them with `$HOSTCC` into
`$HOSTDIR/bin`, which is the first in the `PATH`, or take those of the GLib installed here
(`$GLIB_TOOLS`).

What to expect of a new port:

* Libraries are shared (`doc/dynlink.md`), and every `/usr/lib/lib*.so.*` a port installs goes on
  the disk without asking. Modules for `dlopen` have to be shipped by the recipe.
* Threads and `__thread` work (`doc/libc.md`); `-lpthread` is an empty library. There is no
  `pthread_cancel`.
* `ship` keeps symbolic links; `ship_all` ships everything but headers, manuals and the like.
  Translations are only those of `$LANGUAGES` (default: `it`).
* `configure` scripts that check the name of the system take butos for none they know and
  leave out what it does have: see `ports/recipes/xorg-server/recipe` and the patch of xterm.
* Many GNU programs ask `configure` which functions are there: after adding one to the libc, a port
  built before goes on with its own replacement until `ports/port rebuild`.
* Programs that only know `/proc` of Linux are compiled with `-D__linux__`: see
  `ports/recipes/xfce4-systemload-plugin/recipe`.
* GTK 2 programs of before 2015 may want `CFLAGS="-O2 -fcommon"` (variables defined twice) or
  `-fgnu89-inline` (undefined symbols, that only show when a plugin is loaded).
* A program that must be root goes in `scripts/perms.table` with a `?` before its path: it may
  not be on the disk.
* A program of this repository that needs a port is a recipe without `url`, whose `sources` say which
  files to build it again for: `ports/recipes/gtexted/recipe`.
* After changing a library, or the libc, programs don't need to be built again, unless its
  interface has changed.
