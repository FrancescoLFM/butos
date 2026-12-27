# Terminali e console

Negli anni '70 un terminale era una macchina: una tastiera e una stampante, in fondo a un filo. I programmi gli mandavano caratteri e ne ricevevano. La macchina non c'è più, ma il modello è rimasto, e ogni shell, editor e connessione remota ci vive ancora dentro.

<Diagram name="tty" />

## La disciplina di linea

Quando un programma legge dal terminale riceve una riga intera, già corretta: se hai scritto `sl`, cancellato e scritto `ls`, vede solo `ls`. Qualcuno ha tenuto da parte la riga, ha mostrato i caratteri mentre scrivevi e ha gestito Backspace. Non è il programma, e non è la tastiera. È uno strato del kernel, la *disciplina di linea*.

Ecco cosa fa con ogni carattere:

1. È uno di quelli che inviano un [segnale](../processes/signals)? Ctrl+C, Ctrl+Z, Ctrl+\\.
2. Serve a correggere? Cancella un carattere, una parola, la riga.
3. Altrimenti va nella riga in corso, e se ne fa l'*eco* sullo schermo.
4. Con Invio la riga passa nella coda di quelle pronte, e chi legge si sveglia.

```c [src/drivers/tty.h]
    /* Input ready for read(): canonical mode only has whole lines here */
    uint16_t rbuf[TTY_BUF];
    size_t rhead, rcount;
    /* Line being edited (canonical mode) */
    char line[TTY_BUF];
    size_t line_len;
```

Anche Ctrl+D si gestisce qui. Non è un carattere, e non significa "fine": dice "dai a chi legge quello che c'è, adesso". Se non c'è niente, `read` ritorna 0, che per un programma è la fine del file.

Un editor di testo non vuole niente di tutto questo. Ha bisogno di ogni tasto subito, e disegna da solo. Quindi tutto si può spegnere attraverso una struttura, `termios`, un bit per ogni comportamento. Lo fa anche la shell mentre scrivi un comando (è così che funzionano le frecce), e rimette tutto a posto prima di eseguirlo.

## Dietro il terminale

`struct tty` non sa a cosa è collegata. Ha un puntatore a una funzione che stampa, e chi ha un carattere appena arrivato chiama `tty_input`. Ce ne sono di tre tipi:

- la **console**: tastiera e schermo. Quello che vi si stampa va anche sulla porta seriale, ed è per questo che lo vedi nel terminale da cui hai dato `make run`;
- la **porta seriale**, `/dev/ttyS0`;
- gli **pseudo terminali**.

Gli ultimi non hanno hardware: all'altra estremità c'è un programma. `xterm` apre `/dev/ptmx` e ottiene un capo, il *master*. La shell dentro la finestra ha l'altro, `/dev/pts/0`, che per lei è un terminale come tutti. Quello che la shell stampa lo legge `xterm`, che lo disegna; i tasti che premi nella finestra li scrive `xterm`, e la disciplina di linea li tratta come se venissero da una tastiera. `telnetd` fa la stessa cosa, con una connessione di rete al posto della finestra.

## Il linguaggio dello schermo

Come fa un programma a pulire lo schermo, o a scrivere in rosso? Manda sequenze speciali di caratteri, che cominciano con ESC. Vengono dal VT100 della DEC, del 1978:

| Sequenza | Effetto |
|---|---|
| `ESC [ 2 J` | pulisce lo schermo |
| `ESC [ 5 ; 10 H` | cursore a riga 5, colonna 10 |
| `ESC [ 31 m` | testo rosso |
| `ESC [ ? 25 l` | nasconde il cursore |

Le interpreta `src/drivers/vt.c`. È un emulatore: una macchina a stati che riceve un byte alla volta e aggiorna una griglia di celle, ognuna con un carattere e un colore. Non disegna niente. Alla fine di ogni `write` confronta la griglia con quello che c'è sullo schermo, e fa disegnare solo le celle cambiate:

```c [src/drivers/vt.c]
            while (x < cols && want[x] != have[x]) {
                have[x] = want[x];
                x++;
            }
            if (x == start)
                continue;
            display->draw(start, y, x - start, &want[start]);
```

Se un programma stampa mille righe in un colpo solo, quelle già scorse via non vengono mai disegnate. Su una scheda video emulata la differenza è enorme.

<Shot src="texted.png" alt="L'editor texted con un file sorgente C aperto">`texted`, l'editor di butos. È fatto soltanto di sequenze di escape.</Shot>

## Provalo tu

```sh
printf '\033[31mred\033[0m \033[44m blue background \033[0m\n'
stty -a
stty -echo; read x; stty echo; echo "you typed: $x"
tty; ls -l /dev/pts
```

La terza riga è il modo in cui un programma chiede una password.

## Sorgenti

`src/drivers/tty.c`, `src/drivers/tty.h`, `src/drivers/vt.c`, `src/drivers/pty.c`, `src/drivers/console.c`
