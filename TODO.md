# Fatto
- root ext2 con link simbolici (`doc/ext2.md`), FAT32 completo (nomi lunghi, rename, truncate, timestamp), VFS con tmpfs, devfs, procfs
- ELF, timer (PIT, RTC), processi in ring 3, scheduler preemptive, fork/exec/wait, segnali, job control
- libc propria (C99 + POSIX), shell POSIX, coreutils, strumenti di testo e di sistema, make, editor
- compilatore C nativo (TinyCC) che compila anche se stesso
- rete: socket `AF_UNIX` e `AF_INET`, driver e1000, ARP, IPv4, ICMP, UDP, TCP, client DHCP, resolver DNS, `ifconfig`, `route`, `ping`, `host`, `nc`, `wget` (anche HTTPS, con Mbed TLS), `httpd`
- utenti e gruppi: permessi su tutti i filesystem (anche FAT32), setuid, `login`, `su`, `sudo`, `passwd`, `adduser`...
- grafica: `/dev/fb0` compatibile con fbdev di Linux, driver Bochs/QEMU/VirtualBox e VESA VBE, console su framebuffer, `fbset`
- input: tastiere, mouse e tablet PS/2 e USB in `/dev/input`, compatibili con evdev di Linux
- USB: controller UHCI, OHCI, EHCI e xHCI, hub, dischi, avvio da chiavetta, collegamento a caldo (`doc/usb.md`, `make test-usb`)
- thread (futex, TLS, pthread e semafori nella libc), fork copy-on-write, `mmap` condiviso di file e memoria
- X server (`Xfbdev`) con `twm`, `xterm`, `xclock`, `xeyes` (`make xorg`, poi `startx`), sistema di build per i port (`ports/port`)
- librerie condivise: linker dinamico, `dlopen`, libc e librerie di X condivise (`doc/dynlink.md`)
- desktop Xfce 4.12 con GTK 2, D-Bus, Thunar e terminale (`make xfce`, poi `startxfce4`, `doc/xfce.md`), in italiano
- applicazioni: browser (NetSurf), posta (Sylpheed), Mousepad, Ristretto e miniature, Xarchiver, Orage, gestore dei processi, istantanee, note, appunti, notifiche, blocco dello schermo (xscreensaver), plugin del pannello
- `inotify`, DMA per il disco, MIT-SHM, locale, `gettext` e `iconv` nella libc
- test automatici headless (`make test`)

# Prossimi passi
## Desktop (Xfce, vedi doc/xfce.md)
- login grafico, avvio del desktop all'accensione
- blocco dello schermo anche per root, un browser con JavaScript moderno, `zip`/`unzip`
- cambio di risoluzione con X avviato (RandR)
- accelerazione: provare su una scheda vera le copie dalla memoria di `nv50.c` (`fbset -a test`, `doc/video.md`), poi accenderlo all'avvio (`accel_tested`), altre famiglie (Radeon, Intel, virtio-gpu)
- audio, dischi rimovibili

## Kernel
- USB: prove su altro hardware vero (finora un vecchio ThinkPad, da chiavetta)
- priorità nello scheduler (`nice`)
- ext2: `fsck` dentro butos, journal
- capability, limiti di risorse (`setrlimit`), quote
- swapping
- più di un core: SMP
- rete: window scaling e SACK, IPv6, altri driver (virtio-net, rtl8139)
- ACPI completo invece del power-off specifico di QEMU

## Userland
- `awk` completo (se non presente), `vi`, `less`, `patch`
- un server SSH (`telnetd` trasmette le password in chiaro), `who`/`last`, scadenza delle password, TLS in `httpd`, controllo delle revoche in `wget`, CGI in `httpd`
- fusi orari nella libc, `sigaltstack`
- shell: espansione della history (`!!`, `fc`), array

## Toolchain
- programmi dinamici e librerie condivise con tcc
- compilare la libc con tcc dentro butos (self-hosting completo del sistema)
- un assembler/linker GNU-compatibile, porting di altro software
- script di configurazione della build
