# La libreria C

Le system call sono poche e grezze: `write` prende byte, non `%d`. `malloc` non è una di loro, e nemmeno `printf`, `qsort`, `strlen`. Quello che i programmatori chiamano "C" è in gran parte una libreria, e senza non si può nemmeno compilare un programma scritto per Unix.

Butos ha la sua, in `userland/libc/`: circa 28.000 righe, non molte meno del kernel.

## Prima di main

Un programma non parte da `main`. Il [kernel salta](../processes/exec) a `_start`, con gli argomenti sullo stack:

```asm [userland/libc/crt/crt1.s]
_start:
    xorl %ebp, %ebp             # outermost frame for backtraces
    movl %esp, %eax             # -> argc
    andl $-16, %esp             # the ABI wants a 16 byte aligned stack at calls
    subl $8, %esp
    pushl %eax
    pushl $main
    call __libc_start
```

`__libc_start` trova `environ`, prepara la memoria del thread, esegue i costruttori, e infine:

```c [userland/libc/src/start/libc_start.c]
    exit(main(argc, argv, envp));
```

Eccolo: il valore ritornato da `main` diventa lo stato di uscita. Ed `exit` non è immediata. Chiama le funzioni registrate con `atexit`, poi scrive quello che è rimasto nei buffer di `stdio`. Un programma ucciso da un segnale non passa di qui, e perde le ultime righe che aveva "stampato".

## errno

Per gli errori il kernel ritorna un numero negativo. La convenzione del C è diversa: -1, e il motivo in `errno`. La traduzione sta in una funzione:

```c [userland/libc/src/internal/syscall.h]
static inline long __sysret(long r)
{
    if ((unsigned long) r > -4096UL) {
        errno = (int) -r;
        return -1;
    }
    return r;
}
```

Il confronto è tra numeri senza segno perché `mmap` può ritornare un indirizzo oltre i 2 GiB, che come numero con segno sembrerebbe negativo.

## malloc

`brk` e `mmap` danno pagine intere; i programmi chiedono 24 byte. `malloc` compra all'ingrosso e vende al dettaglio.

Ogni blocco ha una piccola intestazione con la sua dimensione. Da un blocco si raggiunge il successivo sommando la dimensione, e il precedente se è libero: così un blocco liberato si fonde subito con i vicini, senza cercare. Quelli liberi sono in 96 liste, per dimensione, e trovarne uno della misura giusta richiede poco tempo. I blocchi da 256 KiB in su hanno una mappatura propria, e quando si liberano tornano davvero al sistema.

## printf, ovvero la difficoltà di 0,1

Con gli interi è facile. Ma in binario 0,1 non esiste: il `double` più vicino è 0,1000000000000000055511151231257827... Quante cifre bisogna stampare, e sono giuste?

Il modo semplice, moltiplicare per 10 e prendere le cifre, accumula errori. La libreria calcola con interi lunghi quanto serve, in `userland/libc/src/fp/`, quindi ogni cifra è quella giusta, anche per `printf("%f", 1e300)`, che ne ha 301 prima del punto. Lo stesso vale per la lettura: `strtod` dà sempre il numero più vicino. Se stampi con 17 cifre e rileggi, ritrovi gli stessi bit.

## Due forme

La libreria viene compilata due volte. `libc.a` viene copiata nei programmi (*statica*); `libc.so.1` è un file solo condiviso da tutti, ed è il [prossimo capitolo](dynamic-linker). `init` e `sh` sono statici di proposito: se `/lib` si rompe, deve restare qualcosa con cui ripararla.

## Fin dove arriva

Tutto il C99, gran parte di POSIX, e quello che è servito per compilare X e GTK: `iconv`, `gettext`, thread, espressioni regolari. Le funzioni si provano due volte: sull'host, confrontando i risultati con la sua libreria, e dentro butos.

Non ci sono: i locale, a parte i nomi di giorni e mesi in italiano; `pthread_cancel`; gli angoli più oscuri di `wchar.h`.

## Provalo tu

```sh
cat > f.c <<'END'
#include <stdio.h>
#include <unistd.h>
int main(void)
{
    printf("%.20f\n%.3f %a\n", 0.1, 2.0005, 0.1);
    printf("lost");
    fflush(NULL);
    printf(" or not");
    _exit(0);
}
END
cc -o f f.c && ./f; echo
```

`_exit` è la system call, senza le pulizie: " or not" resta nel buffer, per sempre.

## Sorgenti

`userland/libc/crt/crt1.s`, `userland/libc/src/malloc/malloc.c`, `userland/libc/src/stdio/printf.c`, `doc/libc.md`
