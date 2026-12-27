# Eseguire un programma

`fork` fa una copia del processo; `execve` sostituisce ciò che esegue. Il processo resta lo stesso: stesso numero, stesso padre, stessi file aperti. Tutto quello che ha in memoria viene buttato e rifatto a partire da un file.

## Cosa c'è nel file

I programmi sono in formato ELF. Al kernel ne interessa una parte sola, i *program header*: un breve elenco che dice "prendi questi byte del file, mettili a questo indirizzo, con questi permessi". Di solito sono due o tre: il codice, leggibile ed eseguibile; le costanti; le variabili, scrivibili.

Uno degli header può essere di un altro tipo, `PT_INTERP`: è il percorso di un altro programma da caricare insieme a questo. È il linker dinamico, che ha [un capitolo tutto suo](../programs/dynamic-linker).

## Caricare senza leggere

Il kernel non legge il programma. Crea le regioni, collegate al file, e lascia fare il resto ai [page fault](../memory/address-spaces):

```c [src/proc/exec.c]
        if (!err)
            err = mm_map_image(mm, start, file_end, elf_prot(ph->p_flags), vp, ph->p_offset / PAGE_SIZE);
        if (!err && ph->p_memsz > ph->p_filesz)
            err = zero_tail(mm, data_end, MIN(file_end, vaddr + ph->p_memsz));
```

La seconda istruzione è per le variabili senza valore iniziale. Non sono nel file (sarebbe uno spreco di zeri), quindi la dimensione di un segmento in memoria è maggiore di quella nel file, e la differenza si deve leggere come zero. Le pagine intere sono facili, sono normale memoria vuota. L'ultima pagina del file è a metà tra le due cose, e la sua coda va pulita a mano.

Un programma di alcuni megabyte, come il browser, parte caricando poche pagine. Quelle mai eseguite non vengono mai lette.

## Il primo stack

Come fa un programma a ricevere i suoi argomenti? Il kernel glieli scrive sullo stack, prima di avviarlo:

```text
0xC0000000  stringhe: "ls" "-l" "HOME=/root" ...
            vettore ausiliario: dimensione pagina, entry point, utente...
            NULL
            envp[0], envp[1] ...
            NULL
            argv[0], argv[1] ...
    ESP ->  argc
```

Questa disposizione è uguale su ogni Unix per i386. Le prime istruzioni della libreria C prendono `argc` da lì, calcolano dove sono `argv` ed `envp`, e chiamano `main`. Il *vettore ausiliario* è per la libreria e per il linker: quello che devono sapere e non potrebbero scoprire da soli.

## Gli script

Se il file comincia con `#!`, il resto della riga è l'interprete. Il kernel lo mette davanti agli argomenti e ricomincia con quel programma:

```c [src/proc/exec.c]
        err = shebang_argv(line, path, argv);
        if (err)
            return err;
        /* The interpreter is the first word of the new argv */
        return exec_image(p, argv->buf, argv, envp, depth + 1);
```

Così `./script a b` diventa `/bin/sh ./script a b`. Anche l'interprete può essere uno script, fino a una certa profondità: due script che si nominano a vicenda non finirebbero mai.

## Il punto di non ritorno

Se il file non esiste, o è danneggiato, `execve` ritorna un errore e il programma va avanti. Quindi tutto ciò che può fallire si fa su un *nuovo* spazio di indirizzi, mentre quello vecchio è ancora al suo posto. I due si scambiano solo quando nulla può più andare storto. A quel punto:

- gli altri thread del processo terminano;
- i file aperti con `O_CLOEXEC` si chiudono;
- i gestori dei segnali tornano a quelli predefiniti, perché le funzioni a cui puntavano non ci sono più;
- se il programma è *set-user-ID*, come `su`, il processo prende l'identità del suo proprietario.

## Scelte e limiti

I programmi sono a indirizzi fissi, e anche quelli indipendenti dalla posizione vengono caricati sempre nello stesso punto. I sistemi in uso scelgono ogni volta un indirizzo a caso, per rendere più difficili gli attacchi (ASLR). Qui ha contato di più il debug.

## Provalo tu

```sh
od -A d -t x1 -N 64 /bin/ls
printf '#!/bin/echo I was called as:\n' > /tmp/args; chmod +x /tmp/args; /tmp/args a b
```

Il file comincia con `7f 45 4c 46`, cioè `7f` ed "ELF". La seconda riga mostra cosa fa il kernel con uno script. `/tmp/args` è diventato un argomento di `echo`.

## Sorgenti

`src/proc/exec.c`, `doc/dynlink.md`
