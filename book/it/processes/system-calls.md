# System call

Un programma nel ring 3 sa calcolare, e nient'altro. Non può raggiungere il disco, lo schermo, un altro processo. Per tutto ciò che sta fuori dalla sua memoria deve chiedere al kernel. L'elenco di quello che si può chiedere è l'interfaccia delle *system call*, ed è la vera definizione di un sistema operativo: i programmi non ne vedono altro.

<Diagram name="syscall" />

## La convenzione

Il numero della chiamata va in EAX, fino a sei argomenti in EBX, ECX, EDX, ESI, EDI, EBP. Poi `int $0x80`, l'unico dei 256 interrupt che il ring 3 può sollevare per questo scopo. Il risultato torna in EAX: un valore negativo tra -4095 e -1 è un codice di errore.

```c [include/uapi/butos/syscall_raw.h]
static inline long __syscall3(long n, long a, long b, long c)
{
    long r;
    __asm__ __volatile__ ("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}
```

È la convenzione di Linux su i386, ma i numeri non sono gli stessi: un programma per Linux non gira su butos senza essere ricompilato.

## Nel kernel

Lo smistamento è una tabella di funzioni e una riga che le chiama:

```c [src/sys/syscall.c]
    if (nr < SYS_MAX && syscall_table[nr] != NULL)
        ret = syscall_table[nr]((long) tf->ebx, (long) tf->ecx, (long) tf->edx,
                                (long) tf->esi, (long) tf->edi, (long) tf->ebp);
    else
        ret = -ENOSYS;
```

Gli interrupt, spenti fin qui, vengono riaccesi subito prima: una system call può essere lunga, e l'orologio deve andare avanti.

`ENOSYS` per i numeri sconosciuti conta più di quanto sembri. Un programma compilato per un butos più recente riceve un errore che può gestire, non un crash.

## Mai fidarsi di chi chiama

Tutto quello che arriva dalla modalità utente può essere sbagliato, per errore o di proposito. Le regole sono poche e senza eccezioni:

- un puntatore di un programma si usa solo attraverso `copy_from_user`, `copy_to_user` e `strncpy_from_user`, che controllano che sia sotto il kernel e [sopravvivono a un fault](../memory/address-spaces);
- i dati si copiano nel kernel *prima* e si controllano *dopo*, sulla copia. Altrimenti un altro thread potrebbe cambiarli tra il controllo e l'uso;
- una nuova operazione privilegiata comincia con `if (!is_root()) return -EPERM;`.

Dimenticare la prima regola è la falla classica. Se `read` scrivesse direttamente a qualsiasi indirizzo riceva, ogni programma potrebbe farle sovrascrivere il kernel.

## Un'interfaccia che non cambia

I numeri e le strutture sono in `include/uapi/butos/`, incluso sia dal kernel sia dalla libreria C. Questi file sono *congelati*: si aggiunge in fondo, non si rinumera e non si sposta. Ci sono programmi già compilati che ne dipendono.

La tabella di tutte le chiamate è nell'[appendice](../appendix/syscalls). Sono circa 120. Linux ne ha più di 400, ma molte sono versioni nuove di altre più vecchie: butos ha potuto partire da quella buona.

## Interrotta

Un programma aspetta in `read`, e gli arriva un segnale. Il kernel deve lasciargli eseguire il gestore, quindi l'attesa si interrompe. Cosa ritorna `read`?

All'interno del kernel, `-ERESTARTSYS`, che nessun programma vede mai. Vuol dire "non è stato fatto niente, si può ricominciare". Se il gestore è stato installato con `SA_RESTART`, o se non c'era nessun gestore, il kernel riporta indietro il contatore di programma di due byte, la lunghezza di `int $0x80`: il programma riesegue la chiamata senza saperlo. Altrimenti la chiamata ritorna `EINTR`.

## Provalo tu

Questo programma fa a meno della `write` della libreria C:

```sh
cat > raw.c <<'END'
#include <stdio.h>
#include <butos/syscall_raw.h>
int main(void)
{
    __syscall3(SYS_write, 1, (long) "hello\n", 6);
    printf("bad pointer: %ld\n", __syscall3(SYS_write, 1, 0xC0100000, 6));
    printf("no such call: %ld\n", __syscall0(9999));
    return 0;
}
END
cc -o raw raw.c && ./raw
```

-14 è `EFAULT`: l'indirizzo è del kernel, che non te lo lascia stampare. -38 è `ENOSYS`.

## Sorgenti

`src/sys/syscall.c`, `src/sys/sys_proc.c`, `src/arch/uaccess.c`, `include/uapi/butos/syscall.h`
