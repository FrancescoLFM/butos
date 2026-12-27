# La shell

`/bin/sh` è un programma come gli altri. Non ha poteri speciali: quello che fa lo potrebbe fare qualsiasi programma. Ma ha due nature. È il posto dove scrivi i comandi, ed è un linguaggio di programmazione, con variabili, cicli e funzioni. `userland/sh/` le ha entrambe, in meno di 10.000 righe.

## Il ciclo

Ridotta all'osso, una shell è questo:

1. leggi una riga;
2. `fork`;
3. nel figlio, `execve` del comando;
4. nel padre, `wait`.

Tra `fork` ed `exec` c'è un intervallo in cui il figlio è ancora la shell, ma è già un altro processo. È lì che avvengono le redirezioni. Per `ls > elenco`, il figlio apre `elenco`, lo mette al posto del descrittore 1, e poi diventa `ls`. `ls` scrive sul descrittore 1, come sempre, e non ne sa niente. Per questo Unix ha due chiamate dove altri ne hanno una.

## Le pipeline

`ls | sort | head` sono tre figli e due [pipe](../files/synthetic). A ogni figlio si sostituiscono uno o entrambi i descrittori standard:

```c [userland/sh/exec.c]
            if (i < n->pipe.n - 1) {
                close(pfd[0]);
                if (pfd[1] != 1) {
                    dup2(pfd[1], 1);
                    close(pfd[1]);
                }
            }
```

Le `close` contano quanto il resto. Un'estremità di scrittura lasciata aperta da qualche parte, e `sort` aspetterebbe per sempre una fine del file che non può arrivare.

## Dal testo ai comandi

Il parser è un classico, del tipo descritto nei libri di testo: legge parole e operatori e costruisce un albero. `a && b | c` diventa un nodo "e" con `a` da una parte e la pipeline dall'altra.

La vera complessità è nelle parole. `"$HOME"/*.c` deve passare, in quest'ordine, per:

1. la sostituzione delle variabili, di `$(comandi)` e di `$((aritmetica))`;
2. la divisione in più parole, dove il *risultato* di una sostituzione contiene spazi;
3. `*` e `?`, confrontati con i nomi dei file;
4. la rimozione delle virgolette.

Le virgolette cambiano il comportamento di ogni passo, e possono coprire una parte di una parola. La shell ricorda quindi per ogni *singolo carattere* se era tra virgolette. È il motivo per cui `"$file"` e `$file` sono cose diverse quando il nome contiene uno spazio: con le virgolette il passo 2 si salta.

## Cosa non può essere un programma

Perché `cd` è incorporato nella shell? Perché la cartella di lavoro è del processo. Un `/bin/cd` cambierebbe la propria, e uscirebbe. Lo stesso vale per `exit`, `export`, `read`, `wait`. Altri, come `echo` e `test`, sono incorporati solo per fare prima: esiste anche `/bin/echo`.

## Scrivere

Quando è interattiva, la shell mette il [terminale](../devices/terminals) in modalità grezza e fa da sola la correzione: frecce, cronologia, completamento con Tab. Poi deve gestire i job: ogni pipeline nel suo gruppo, il terminale assegnato a quello in primo piano, e ripreso alla fine. Se si dimentica quest'ultimo passo, la shell ferma se stessa alla prossima `read`, perché si trova in sottofondo.

## Provalo tu

```sh
x='a  b'; echo $x; echo "$x"
for i in 1 2 3; do echo $i; done | (read a; read b; echo $b)
echo hello | read v; echo "v is: $v"
f() { [ $1 -le 1 ] && echo 1 || echo $(($1 * $(f $(($1 - 1))))); }; f 10
```

Nella terza riga `v` è vuota: ogni parte di una pipeline è un figlio, e le sue variabili muoiono con lui. L'ultima riga calcola un fattoriale, creando un processo per livello.

## Sorgenti

`userland/sh/parse.c`, `userland/sh/expand.c`, `userland/sh/exec.c`, `userland/sh/jobs.c`, `doc/shell.md`
