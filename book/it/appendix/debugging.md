# Debug e test

## Quando il kernel si ferma

Un errore da cui il kernel non può riprendersi è un *panic*: stampa cosa è successo, i registri e la catena delle chiamate di funzione, sullo schermo e sulla porta seriale, e si ferma. I numeri sono indirizzi nel kernel. Per sapere di quale funzione sono, sull'host:

```sh
i686-elf-addr2line -f -e src/butos 0xc0112a40
```

(Su Linux il comando è semplicemente `addr2line`.)

## Con gdb

```sh
make -C src clean && make -C src OPT=-O0
make
make debug
```

La prima riga compila il kernel senza ottimizzazioni, così il debugger può seguirlo riga per riga. `make debug` avvia QEMU fermo e collega `gdb`, che si ferma a `kmain`. Alcuni comandi utili:

```text
(gdb) break vmm_handle_fault
(gdb) continue
(gdb) backtrace
(gdb) print *current
(gdb) print *current_thread->tf
```

::: warning ATTENZIONE
Quando esci, `make debug` chiude tutti i QEMU in esecuzione sulla tua macchina, non solo il suo.
:::

## Stampare

`printk` nel kernel, `printf` nei programmi: resta lo strumento più usato. I messaggi del kernel si rileggono con `dmesg`. Tutto quello che si stampa sulla console va anche sulla porta seriale, cioè nel terminale da cui hai dato `make run`: da lì si può copiare, o salvare in un file.

## I test

```sh
make test
```

Costruisce un'immagine con i programmi di test, la avvia due volte senza finestra, li esegue tutti, e alla fine controlla le partizioni. I programmi sono più di 150, a gruppi:

| Gruppo | Cosa prova |
|---|---|
| `kernel` | le system call, chiamate direttamente, senza libreria |
| `fs` | i file system: riempiono il disco, cancellano file aperti, confrontano con una copia in memoria |
| `libc`, `libcso` | la libreria C, statica e condivisa |
| `sh`, `coreutils`, `text`, `sys`, `make` | shell e comandi |
| `net` | la rete, su un loopback che perde pacchetti |
| `auth` | utenti, `su`, `sudo`, e tentativi di aggirarli |
| `dl` | linker dinamico |
| `tcc` | il compilatore, che compila se stesso |

Perché due volte? Perché quello che ha scritto il primo avvio deve ritrovarlo il secondo. E nel secondo tastiera e mouse sono USB.

Il log è in `build/test.log`. Un test è un programma che finisce con 0 se tutto è andato bene, quindi aggiungerne uno è facile: un file in `tests/`, nella cartella del suo gruppo.

```sh
make test-usb               # i controller USB, uno per uno
make -C userland/libc hosttest      # parti della libreria, sull'host
```

## Questo libro

Gli estratti di codice sono controllati con i sorgenti: `make book` fallisce se uno non corrisponde più, se un file citato qui è stato tolto, o se le due lingue si sono allontanate. Il libro si aggiorna con il codice, oppure non si pubblica.

## Sorgenti

`src/arch/panic.c`, `scripts/run_tests.sh`, `scripts/test_usb.py`, `scripts/check_book.py`
