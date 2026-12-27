# Compilarlo e avviarlo

Butos si compila su un altro sistema e gira in QEMU, un emulatore di un intero PC. Non si installa nulla sulla tua macchina e non servono diritti di amministratore: il risultato è un solo file, l'immagine di un disco.

## Cosa serve

Su macOS, con [Homebrew](https://brew.sh):

```sh
brew install i686-elf-gcc qemu gdb dosfstools
```

Su Linux: un GCC capace di fare programmi a 32 bit (il pacchetto si chiama `gcc-multilib` o `lib32-glibc`), `qemu-system-x86_64`, Python 3, e `dosfstools` per i test.

Su Linux si usa il compilatore del sistema; su macOS, che non ne ha uno per programmi ELF, il cross compiler `i686-elf-`. La scelta avviene in `toolchain.mk`.

## Compilare

```sh
git clone -b dev https://github.com/FrancescoLFM/butos
cd butos
make
```

`make` compila il boot loader, il kernel, la libreria C, tutti i programmi e il compilatore. Li installa in una cartella, `build/sysroot`, organizzata come la radice del sistema, e la trasforma in una partizione ext2 dentro `qemu/vhdd.img`.

::: warning ATTENZIONE
Ogni `make` riscrive l'immagine del disco per intero. Quello che avevi salvato dentro butos va perso.
:::

## Avviare

```sh
make run
```

Si apre una finestra con la console di butos; la stessa console è anche nel terminale da cui hai dato il comando, attraverso una porta seriale emulata. Fai login come `root`: non c'è password finché non ne metti una con `passwd`.

Qualcosa per cominciare:

```sh
ls -l /bin                  # i comandi
ps -ef                      # cosa sta girando
cat /proc/meminfo           # la memoria, vista dal kernel
texted hello.c              # l'editor: Ctrl+S salva, Ctrl+Q esce
cc -o hello hello.c && ./hello
poweroff
```

<Shot src="compile.png" alt="La console di butos: un programma C viene mostrato, compilato con cc ed eseguito">Un programma C compilato ed eseguito dentro butos.</Shot>

Le opzioni si passano a `make run` come variabili:

| Comando | Effetto |
|---|---|
| `make run FWD="tcp:127.0.0.1:8080-:80"` | la porta 8080 della tua macchina arriva alla 80 di butos |
| `make run USB=xhci` | tastiera e mouse sono dispositivi USB |
| `make run VGA=cirrus` | un'altra scheda video |
| `make vnc` | lo schermo su un server VNC invece che in una finestra |

## Con il desktop

```sh
make xfce                   # una volta sola, dopo make
make run
```

Il primo comando scarica circa 125 pacchetti e li compila. Ci vogliono più o meno un quarto d'ora su una macchina veloce, 2,5 GB di disco e qualche strumento in più dalla tua parte (li elenca `doc/xfce.md`). Da quel momento il desktop fa parte di ogni immagine; lo avvia `startxfce4`.

## Se non funziona

`make test` avvia il sistema senza finestra, ci esegue più di 150 programmi di test, due volte, e alla fine controlla il disco. Se passa, la compilazione è buona. L'appendice su [debug e test](../appendix/debugging) dice di più.
