# Thread e futex

Un programma può voler fare più cose insieme *sugli stessi dati*: un browser scarica un'immagine mentre tu scorri la pagina. Con i processi, i dati dovrebbero andare avanti e indietro. I thread condividono tutta la memoria; il difficile è non pestarsi i piedi.

## Nel kernel, quasi niente

Dato che il kernel [tiene già separati processi e thread](scheduler), creare un thread è più facile di una `fork`. Non c'è uno spazio di indirizzi da clonare né file da copiare: uno stack del kernel, un trapframe con l'indirizzo di partenza e lo stack preparato dal programma, e via in coda.

```c [src/proc/proc.c]
    t->tf->eflags = EFLAGS_IF;
    t->tf->eip = entry;
    t->tf->useresp = sp;
    thread_setup_context(t);
    sched_enqueue(t);
```

Il resto di quello che i programmatori chiamano thread, le funzioni `pthread`, sta nella libreria C: alloca lo stack con `mmap`, conserva il risultato per `pthread_join`, chiama i distruttori.

### Le variabili di ogni thread

`errno` è una variabile globale, ma due thread che falliscono insieme non devono sovrascriversela. A ogni thread serve la sua copia, da raggiungere in fretta. Su i386 il trucco è il registro di segmento `%gs`: ogni thread ha un segmento che comincia da un blocco tutto suo, e il kernel lo cambia a ogni passaggio. `%gs:0` è la stessa istruzione per tutti e dà a ciascuno un indirizzo diverso. La parola chiave `__thread` del compilatore si basa su questo.

Ciò che è condiviso diventa un problema anche per il kernel. Mentre un thread dorme in `read`, un altro può chiudere lo stesso file. Il kernel deve trattenere il file fino alla fine della chiamata, e ricontrollare tutto il resto che sapeva del processo.

## Lock, quasi sempre senza kernel

Due thread eseguono `count++`. Ognuno legge il valore, aggiunge uno, lo scrive. Se il cambio avviene nel mezzo, un incremento va perso. Un *mutex* ne lascia passare uno alla volta.

Chiedere al kernel a ogni lock sarebbe caro: centinaia di cicli, per qualcosa che quasi sempre trova la porta aperta. La soluzione è il *futex*, fast user-space mutex. Il lock è un intero nella memoria del programma:

- 0: libero
- 1: preso
- 2: preso, e forse qualcuno aspetta

Prendere un lock libero è una sola istruzione del processore, compare-and-swap: "se è 0, scrivi 1", in un passo unico che nessuno può spezzare. Nessuna system call. Lasciarlo è un altro scambio. Il kernel entra in gioco solo quando il valore dice che qualcuno sta aspettando:

```c [userland/libc/src/thread/sync.c]
    /* Whoever takes it next may destroy it: after the exchange only its address is used */
    if (__sync_lock_test_and_set(&m->__lock, 0) == 2)
        __futex_wake(&m->__lock, 1);
```

## Dormire su un numero

Il kernel offre appena due operazioni. `FUTEX_WAKE` sveglia chi dorme su un indirizzo. `FUTEX_WAIT` mette a dormire, *ma solo se la memoria contiene ancora un certo valore*:

```c [src/proc/futex.c]
    if (copy_from_user(&now, (void *) addr, sizeof(now)))
        return -EFAULT;
    if (now != val)
        return -EAGAIN;
```

Perché la condizione? Pensa a un thread che trova il lock preso e decide di dormire. Prima che arrivi nel kernel, chi lo aveva lo lascia e sveglia tutti. Non c'è ancora nessuno. Poi il nostro thread si addormenta, e nessuno lo sveglierà mai. Controllare il valore dentro il kernel, dove nessun altro thread può mettersi in mezzo, chiude il buco.

Il kernel non sa niente di mutex. Non sa nemmeno che il lock esiste, finché qualcuno non ci si mette in attesa: non c'è nulla da creare né da distruggere. Variabili di condizione, semafori, lock lettori-scrittori e `pthread_join` sono tutti costruiti con queste due operazioni.

## Quale indirizzo?

La chiave di un futex non è semplicemente l'indirizzo. Due processi possono condividere un pezzo di memoria mappato a indirizzi diversi, e un lock lì dentro deve funzionare. Per la memoria condivisa il kernel usa l'[oggetto](../memory/cow-and-mmap) e la posizione al suo interno.

## Limiti

Il processore è uno, quindi i thread non girano mai nello stesso istante: servono a strutturare un programma e ad aspettare più cose, non ad andare più veloci. Chi dorme viene svegliato in ordine di arrivo, senza priorità.

## Provalo tu

```sh
cat > race.c <<'END'
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
volatile long count;
pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
int use_lock;
long next(long n) { return n + 1; }
void *work(void *arg)
{
    for (int i = 0; i < 20000000; i++) {
        if (use_lock) pthread_mutex_lock(&m);
        count = next(count);
        if (use_lock) pthread_mutex_unlock(&m);
    }
    return arg;
}
int main(int argc, char **argv)
{
    pthread_t a, b;
    use_lock = argc > 1;
    pthread_create(&a, NULL, work, NULL);
    pthread_create(&b, NULL, work, NULL);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    printf("%ld\n", count);
    return 0;
}
END
cc -o race race.c && ./race; ./race; ./race lock
```

Senza lock il risultato dovrebbe essere 40000000, e invece ne mancano milioni. Quando il timer arriva tra la lettura di `count` e la scrittura, il thread riprende, più tardi, con un valore vecchio, e cancella tutto quello che l'altro ha contato nel frattempo. La funzione `next` serve ad allungare l'intervallo: con un semplice `count++` l'errore c'è ancora, ma così raro che un test difficilmente lo troverebbe.

## Sorgenti

`src/proc/futex.c`, `src/proc/proc.c`, `userland/libc/src/thread/sync.c`, `include/uapi/butos/thread.h`
