# Segnali e job control

Premi Ctrl+C e il programma finisce. Non stava leggendo la tastiera; magari era in un ciclo infinito. Qualcosa è dovuto intervenire da fuori. È un *segnale*: un piccolo numero consegnato a un processo, in qualsiasi momento, che gli fa fare qualcosa che non stava facendo.

## Cosa può succedere

Per ognuno dei 31 segnali un processo può scegliere:

- l'azione **predefinita**: per quasi tutti, terminare; per `SIGCHLD`, niente; per `SIGTSTP`, fermarsi;
- **ignorarlo**;
- **gestirlo** con una propria funzione.

`SIGKILL` e `SIGSTOP` non danno scelta: deve esserci un modo per liberarsi di qualsiasi programma. Un segnale si può anche *bloccare* per un po'. Non va perso, resta *pendente* finché non viene sbloccato.

## Inviare e consegnare

Inviare è quasi niente: si imposta un bit nella maschera dei segnali pendenti e, se il processo dormiva, lo si sveglia. Può farlo anche il gestore di un interrupt.

Tutto il lavoro è nella consegna, che avviene in un punto solo: quando un thread sta per tornare in modalità utente. Lì i suoi registri sono tutti salvati nel trapframe, e non ha in mano niente del kernel. Per questo muore anche un programma in un ciclo infinito: al massimo dieci millisecondi dopo il timer lo porta nel kernel, e sulla via del ritorno il segnale viene trovato.

## Chiamare una funzione nel programma di un altro

Se c'è un gestore, il kernel deve farlo chiamare dal programma, che poi deve andare avanti come se niente fosse. Modifica il trapframe:

```c [src/proc/signal.c]
    tf->useresp = sp;
    tf->eip = (uint32_t) act->sa_handler;
    tf->eax = (uint32_t) sig;
```

Quando il thread torna in modalità utente non riprende da dov'era, ma dalla prima istruzione del gestore. Il punto dov'era, tutti i suoi registri, lo stato in virgola mobile e la maschera dei segnali bloccati sono stati scritti poco prima sul suo stesso stack, in una `struct sigframe`.

E alla fine del gestore? È una normale funzione C, e torna con `ret` all'indirizzo in cima allo stack. Il kernel ci ha messo l'indirizzo di un pezzo di codice che fa la system call `sigreturn`, la quale rilegge il frame e ripristina tutto.

Nota chi tiene i registri salvati: il programma. Potrebbe cambiarli prima di tornare, e alcuni programmi lo fanno di proposito. Quindi `sigreturn` non può fidarsi. Di EFLAGS, per esempio, lascia passare solo i bit innocui, altrimenti un programma potrebbe darsi da solo il diritto di parlare con l'hardware.

## Le eccezioni diventano segnali

Una divisione per zero, un puntatore sbagliato, un'istruzione non valida: il [gestore delle eccezioni](../power-on/interrupts) invia il segnale corrispondente al thread che ha sbagliato. Normalmente il processo termina, e la shell stampa "Segmentation fault". Un programma che gestisce `SIGSEGV` può farci qualcosa, persino riparare la pagina e continuare.

## Job control

`Ctrl+Z` ferma un programma, `bg` lo fa proseguire in sottofondo, `fg` lo riporta davanti. Qui lavorano insieme tre idee:

- un **gruppo di processi** è un insieme che la shell tratta come una cosa sola, per esempio i comandi di una pipeline;
- una **sessione** è l'insieme dei gruppi di un login, con un terminale;
- il terminale sa quale gruppo è in **primo piano**.

Quando premi Ctrl+C il driver del terminale invia `SIGINT` al gruppo in primo piano. La shell non ne fa parte, quindi sopravvive. Se un programma in sottofondo prova a leggere dal terminale riceve `SIGTTIN` e si ferma, altrimenti ruberebbe i tasti agli altri.

```c [src/drivers/tty.c]
            if (cc[VINTR] && c == cc[VINTR])
                sig = SIGINT;
            else if (cc[VQUIT] && c == cc[VQUIT])
                sig = SIGQUIT;
            else if (cc[VSUSP] && c == cc[VSUSP])
                sig = SIGTSTP;
```

Un processo fermo è uno i cui thread non tornano in modalità utente. `SIGCONT` li rimette in coda.

Il kernel dà solo questi strumenti. È la shell a creare i gruppi, a dire quale è in primo piano e a stampare "Stopped".

## Limiti

Mancano i segnali real-time, che si accodano: qui due segnali uguali inviati prima che il primo sia consegnato sono uno solo. Mancano anche i core file; di un crash resta solo `128 + segnale` come stato di uscita.

## Provalo tu

```sh
trap 'echo caught' INT; kill -INT $$; trap - INT
sleep 100                   # premi Ctrl+Z
jobs; bg; jobs; kill %1
sh -c 'kill -SEGV $$'; echo $?
```

## Sorgenti

`src/proc/signal.c`, `src/drivers/tty.c`, `userland/sh/jobs.c`
