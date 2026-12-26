# Fatto
- filesystem FAT32 completo (nomi lunghi, rename, truncate, timestamp), VFS con tmpfs, devfs, procfs
- ELF, timer (PIT, RTC), processi in ring 3, scheduler preemptive, fork/exec/wait, segnali, job control
- libc propria (C99 + POSIX), shell POSIX, coreutils, strumenti di testo e di sistema, make, editor
- compilatore C nativo (TinyCC) che compila anche se stesso
- rete: socket `AF_UNIX` e `AF_INET`, driver e1000, ARP, IPv4, ICMP, UDP, TCP, client DHCP, resolver DNS, `ifconfig`, `route`, `ping`, `host`, `nc`, `wget` (anche HTTPS, con Mbed TLS), `httpd`
- test automatici headless (`make test`)

# Prossimi passi
## Kernel
- fork copy-on-write, `mmap` condiviso di file
- priorità nello scheduler (`nice`), `setitimer` con risoluzione sotto il secondo
- permessi reali: utenti e gruppi, bit di esecuzione su FAT32 (oggi tutti i file risultano eseguibili)
- swapping
- più di un core: SMP, multithreading (pthread nella libc)
- rete: window scaling e SACK, IPv6, altri driver (virtio-net, rtl8139)
- ACPI completo invece del power-off specifico di QEMU

## Userland
- `awk` completo (se non presente), `vi`, `less`, `tar`, `gzip`, `patch`
- password e `login` (oggi `telnetd` apre una shell di root a chiunque), un server SSH, TLS in `httpd`, controllo delle revoche in `wget`, CGI in `httpd`
- fusi orari e locale nella libc, `SA_SIGINFO`, `sigaltstack`
- shell: espansione della history (`!!`, `fc`), array

## Toolchain
- compilare la libc con tcc dentro butos (self-hosting completo del sistema)
- un assembler/linker GNU-compatibile, porting di altro software
- script di configurazione della build
