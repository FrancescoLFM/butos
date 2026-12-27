# Processi, thread e scheduler

Una macchina con un processore esegue un'istruzione alla volta. Eppure sul desktop ci sono il server X, il gestore delle finestre, il pannello, un terminale, la shell al suo interno. Il kernel ci riesce passando dall'uno all'altro, abbastanza in fretta che nessuno se ne accorga.

## Due strutture

Un tempo Unix aveva un concetto solo, il processo. Con i thread sono due, e butos li tiene separati:

- `struct process` è ciò che si *possiede*: spazio di indirizzi, file aperti, cartella di lavoro, utente, figli;
- `struct thread` è ciò che *gira*: registri, stack del kernel, stato, segnali bloccati.

Un processo parte con un thread e può crearne altri, che condividono tutto quello che il processo possiede. Lo scheduler conosce solo i thread.

Ogni thread ha uno stack del kernel di 16 KiB. Quando entra nel kernel, i suoi registri utente vengono salvati in cima (il [trapframe](../power-on/interrupts)), e il resto serve alle funzioni del kernel che lavorano per lui. Un thread che aspetta un tasto è fermo a metà di `read`, nel profondo del kernel, con le sue variabili locali su quello stack.

<Diagram name="threads" />

## Cambiare stack

Tutto il cambio è qui:

```asm [src/arch/context.s]
switch_context:
    mov     4(%esp), %eax
    mov     8(%esp), %edx
    push    %ebp
    push    %ebx
    push    %esi
    push    %edi
    mov     %esp, (%eax)
    mov     %edx, %esp
    pop     %edi
    pop     %esi
    pop     %ebx
    pop     %ebp
    ret
```

La chiama un thread e ritorna in un altro. Salva sullo stack i registri che una funzione C deve conservare, memorizza il puntatore allo stack, prende quello dell'altro thread e ne ripristina *i suoi* registri. Il `ret` torna dove l'altro thread aveva chiamato la stessa funzione, magari minuti prima.

Un thread nuovo non l'ha mai chiamata. Il suo stack viene quindi preparato a mano, come se l'avesse fatto: il finto indirizzo di ritorno porta a un pezzo di codice che ripristina il trapframe e va in modalità utente.

## Chi è il prossimo

`schedule` mette il thread corrente in fondo alla coda, se può ancora girare, e prende il primo:

```c [src/proc/sched.c]
    next = rq_pop();
    if (next == NULL)
        next = idle_thread;
    need_resched = 0;
    next->state = THREAD_RUNNING;
    next->slice = SCHED_SLICE;
```

Si chiama *round robin*: tutti in fila, cinque tick a testa (50 millisecondi), poi in fondo. Non ci sono priorità. Il resto della funzione cambia quello che appartiene a un thread o a un processo: registri in virgola mobile, stack del kernel nel TSS, page directory.

Un thread lascia il processore in due modi. Può cederlo, perché deve aspettare. Oppure il suo quanto finisce: il timer imposta `need_resched`, e sulla via del ritorno in modalità utente il kernel se ne accorge e chiama `schedule`. Il programma non deve collaborare: questo significa scheduler *con prelazione*.

## Aspettare

Chi aspetta non deve usare il processore. Per ogni cosa che si può aspettare c'è una *coda di attesa*:

```c [src/fs/pipe.c]
    while (p->count == 0) {
        if (p->writers == 0)
            return 0;
        if (f->flags & O_NONBLOCK)
            return -EAGAIN;
        if (sleep_on(&p->read_wait, 0) == -EINTR)
            return -ERESTARTSYS;
    }
```

`sleep_on` toglie il thread dalla corsa, lo mette nella coda e chiama `schedule`. Quando qualcuno scrive nella pipe, `wake_up` rimette in fila tutti quelli della coda. Il `while` non è decorativo: tra il risveglio e il momento in cui il thread gira davvero, un altro può aver svuotato la pipe. Chi si sveglia ricontrolla.

Questo ciclo si trova dappertutto: socket, terminali, `wait`, lock. È lo schema più comune del kernel.

Quando nessuno vuole girare, il thread *idle* esegue `hlt`, che ferma il processore fino al prossimo interrupt. Il tuo portatile non si scalda perché butos sta mostrando un prompt.

## Nascita e morte

`fork` crea un processo uguale al padre: uno spazio di indirizzi [copy-on-write](../memory/cow-and-mmap), gli stessi file aperti, una copia del trapframe. Una riga li rende diversi:

```c [src/proc/proc.c]
    *t->tf = *current_thread->tf;
    t->tf->eax = 0;
```

Il padre riceve il numero del figlio, il figlio riceve 0.

Quando un processo termina, qualcuno potrebbe voler sapere come. Per questo non sparisce: memoria e file vengono liberati, ma la struttura resta, come *zombie*, finché il padre non chiama `wait` e ritira lo stato di uscita. Se il padre muore prima, i figli passano al processo 1, `init`, che per tutto il giorno non fa altro che aspettarli.

Un dettaglio: un thread non può liberare il proprio stack del kernel, perché ci sta in piedi sopra. Lascia un appunto in `reap_pending`, e ci pensa il prossimo thread che gira.

## Provalo tu

```sh
ps -ef
sleep 100 &
cat /proc/$!/status
yes > /dev/null & yes > /dev/null &
sleep 2; ps aux; kill %1 %2 %3
```

I due `yes` hanno circa mezzo processore a testa.

## Sorgenti

`src/proc/sched.c`, `src/proc/proc.c`, `src/proc/proc.h`, `src/arch/context.s`
