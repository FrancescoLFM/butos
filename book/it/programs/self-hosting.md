# Un compilatore all'interno

C'è una soglia che separa un sistema da ammirare da uno da usare: poter scrivere programmi per lui *dentro* di lui. Butos la supera con TinyCC, un compilatore C piccolo e velocissimo, scritto da Fabrice Bellard.

<Shot src="compile.png" alt="La console di butos: un programma C viene mostrato, compilato con cc ed eseguito">Dal sorgente al programma, senza uscire da butos.</Shot>

## Dal sorgente al programma

Quello che GCC fa con quattro programmi (preprocessore, compilatore, assembler, linker), `tcc` lo fa con uno, leggendo il sorgente una volta sola. Genera le istruzioni mentre legge, quasi senza guardarsi indietro: il codice è più lento di quello di GCC, ma un file di migliaia di righe si compila in un batter d'occhio.

Il risultato è un file ELF come quelli descritti in [Eseguire un programma](../processes/exec), collegato con `libc.a`. Il percorso è abbastanza breve da poterlo osservare:

```sh
cc -E hello.c | tail -5     # dopo il preprocessore
cc -c hello.c               # hello.o: codice a cui manca qualche indirizzo
cc -o hello hello.o         # tutto insieme
```

## Cosa richiede un port

Nel repository TinyCC non è modificato. In `ports/tinycc/` ci sono i sorgenti originali e tre patch:

- una gli dice che butos esiste: quali macro definire, dove sono header e librerie;
- una fa funzionare `tcc -run`, che compila in memoria e avvia subito;
- una riguarda il modo in cui viene creato un file temporaneo.

Il difficile era altrove. Un compilatore è un cliente esigente della libreria C: vuole numeri in virgola mobile letti con esattezza, `long long`, `setjmp`, file, memoria.

## La prova del tre

Come si fa a sapere se un compilatore funziona? Gli si fa compilare se stesso.

1. Il `tcc` fatto con GCC sull'host compila i propri sorgenti, dentro butos: si ottiene `tcc2`.
2. `tcc2` compila gli stessi sorgenti: `tcc3`.
3. `tcc2` e `tcc3` devono essere *identici, byte per byte*.

`tcc2` è stato generato da un programma fatto da GCC, `tcc3` da uno fatto da `tcc`. Il sorgente è lo stesso, quindi se sono corretti entrambi devono produrre lo stesso output. Se ci fosse un errore nel codice generato, o nella libreria, o nel kernel, è probabile che in tante operazioni su memoria e file qualcosa verrebbe diverso.

È uno dei test di `make test`. Quando passa, una buona parte del sistema ha lavorato tutta insieme: `exec`, page fault, file system, `malloc`, `printf`.

## E make

Per i programmi di più di un file c'è `make`, scritto per butos. Con `sh`, `make`, `cc`, `ar` e un editor c'è tutto quello che serve per lavorare.

Butos potrebbe compilare butos? Oggi no. Il kernel usa estensioni di GCC che `tcc` non ha, e gli script del linker che il linker di `tcc` non capisce. La libreria, quasi per intero, sì.

## Limiti

I programmi fatti dentro butos sono statici. Non hanno ottimizzazioni degne di nota. Niente C++, niente debugger.

## Provalo tu

```sh
echo 'int main(){puts("no file, no program");}' | tcc -run -
cat > makefile <<'END'
prog: a.o b.o
	cc -o prog a.o b.o
.c.o:
	cc -c $<
END
echo 'int two(void){return 2;}' > a.c
echo 'int two(void); int main(){return two();}' > b.c
make; ./prog; echo $?
```

## Sorgenti

`doc/tcc.md`, `userland/devel/make/main.c`, `tests/tcc/selfhost.c`
