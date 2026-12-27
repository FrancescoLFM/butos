# File che non sono su un disco

"In Unix tutto è un file" non è proprio vero, ma l'idea porta lontano. Se una cosa si può leggere come un file, allora `cat`, `grep` e la shell sanno già usarla. Butos ha tre file system senza disco, e un tipo di file senza file system.

## /tmp: tmpfs

File in memoria. I dati sono in frame, un puntatore ciascuno; le cartelle sono liste. Allo spegnimento sparisce tutto, che è quello che ci si aspetta da `/tmp`.

C'è un bell'effetto secondario. Dato che i dati sono già in frame, un file in tmpfs può essere mappato da più processi senza nessuna copia: `mmap` dà loro [proprio quei frame](../memory/cow-and-mmap). I programmi che vogliono memoria condivisa con un nome usano un file qui.

## /dev: devfs

I dispositivi. Quando apri `/dev/null` ottieni un file aperto la cui `write` non fa niente e dice che è andato tutto bene. I nomi li crea il kernel, in base a quello che ha trovato: senza scheda video non c'è `/dev/fb0`.

| | |
|---|---|
| `null`, `zero`, `full` | inghiotte tutto; zeri senza fine; sempre "disco pieno" |
| `random`, `urandom` | numeri casuali, buoni per le chiavi |
| `tty`, `console`, `ttyS0`, `ptmx`, `pts/` | [terminali](../devices/terminals) |
| `fb0`, `input/` | [schermo](../devices/framebuffer), [tastiera e mouse](../devices/input) |
| `hda`, `hda1`, ... | dischi e partizioni |

I numeri casuali meritano due parole. Un computer è prevedibile, e le chiavi crittografiche non devono esserlo. Il kernel raccoglie quello che lui stesso non può prevedere: l'istante esatto degli interrupt, le piccole variazioni nei tempi delle proprie istruzioni, il generatore del processore se c'è. Mescola tutto nella chiave di un cifrario, ChaCha20, il cui output è ciò che leggi.

## /proc: procfs

Lo stato del kernel, come testo. C'è una cartella per ogni processo, con file come `status`, `stat`, `cmdline`, e i file aperti in `fd/`. Poi quelli globali: `meminfo`, `mounts`, `net/tcp`, `usb`.

Niente è memorizzato. Il testo viene composto all'apertura del file, così chi lo legge in più pezzi vede un quadro coerente.

In questo modo `ps`, `free` e il gestore dei processi del desktop non hanno bisogno di una system call propria: leggono file. I formati sono quelli di Linux, per i programmi che se li aspettano.

I link in `/proc/<pid>/fd` sono speciali. Sembrano link simbolici, ma se un file è stato cancellato il testo del link non porta da nessuna parte, mentre aprirlo funziona. Il kernel non segue il testo: va direttamente al vnode. È l'operazione `follow`, che ha solo procfs.

## Le pipe

`ls | wc -l`: quello che uno scrive, l'altro legge. Una pipe è un buffer di 64 KiB con due file aperti, uno per estremità. Non ha un nome.

Tutto il suo carattere sta in ciò che succede ai limiti:

- leggere da una pipe **vuota** fa aspettare;
- scrivere in una **piena** fa aspettare. Così un programma veloce rallenta al passo del successivo, e `cat enorme | more` non riempie la memoria;
- leggere quando **nessuno può più scrivere** ritorna 0, fine del file;
- scrivere quando **nessuno può più leggere** invia il segnale `SIGPIPE`.

```c [src/fs/pipe.c]
        if (p->readers == 0) {
            signal_send(current, SIGPIPE);
            return done ? (ssize_t) done : -EPIPE;
        }
```

L'ultimo è il motivo per cui `yes | head -1` finisce. `yes` scriverebbe per sempre e non controlla gli errori: quando `head` non c'è più, è il segnale a fermarlo.

Il terzo spiega un bug classico. Se un processo dimentica di chiudere la sua copia dell'estremità di scrittura, chi legge aspetta per sempre, perché qualcuno *potrebbe* ancora scrivere.

## Provalo tu

```sh
ls /proc/self/; cat /proc/self/status
head -c 16 /dev/urandom | od -t x1
echo x > /dev/full; echo "status $?"
yes | head -1
```

## Sorgenti

`src/fs/tmpfs.c`, `src/fs/devfs.c`, `src/fs/procfs.c`, `src/fs/pipe.c`, `src/libs/random.c`
