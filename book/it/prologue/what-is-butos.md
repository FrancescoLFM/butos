# Cos'è butos

Butos è un sistema operativo di tipo Unix per macchine x86 a 32 bit. Ha un kernel, una libreria C, una shell, i comandi di sempre, la rete, utenti con password, e abbastanza di quello che i programmi Unix si aspettano da far girare X Window System e il desktop Xfce.

È nato come programma "bare metal" che stampava caratteri sullo schermo. Oggi, sulla stessa immagine di disco, puoi fare login, scrivere un programma in C, compilarlo, eseguirlo e aprire una pagina web.

<Shot src="login.png" alt="La console di butos dopo il login di root, con l'output di alcuni comandi">La console dopo il primo login.</Shot>

## Perché leggerlo

I kernel usati nel mondo sono difficili da leggere perché devono girare ovunque. Linux supporta decine di architetture e migliaia di dispositivi; le idee ci sono, ma sotto molti strati di generalità. Butos supporta un solo tipo di macchina, un solo processore, e lascia fuori quello che non gli serve. Quando cerchi il punto in cui si risolve un page fault c'è una funzione sola, e sta in una schermata.

Non è però un giocattolo nell'altro senso. Le interfacce sono quelle vere: le system call di POSIX, il formato ext2 su disco, il framebuffer e l'input di Linux. Per questo ci girano programmi scritti da persone che non hanno mai sentito parlare di butos.

## Cosa è nostro e cosa no

| Scritto per butos | Scritto da altri |
|---|---|
| boot loader, kernel | |
| libreria C, linker dinamico | libgcc (aritmetica a 64 bit) |
| init, shell, editor, comandi, `make` | TinyCC, il compilatore dentro il sistema |
| client e server DHCP, DNS, HTTP | Mbed TLS, la crittografia di HTTPS |
| | server X, GTK, Xfce e le sue applicazioni |

In questa tabella manca la toolchain: butos si compila su Linux o macOS con GCC e binutils.

## Come è fatto il libro

Il libro va dal basso verso l'alto. Ogni parte ha bisogno solo delle precedenti:

1. **Accensione**: dal firmware alla prima riga di C.
2. **Memoria**: di chi è ogni pagina, e come ogni processo ha 3 GiB tutti suoi.
3. **Processi**: far girare più cose dei processori che ci sono.
4. **File**: dai settori ai percorsi.
5. **Dispositivi**: terminali, schermo, tastiera, USB.
6. **Rete**: dalla scheda a una pagina web.
7. **Programmi**: la libreria, il linker, la shell, il compilatore.
8. **Desktop**: cosa è servito per far girare software scritto per Linux.

Devi conoscere il C. Non serve sapere come funziona un kernel: ogni capitolo spiega prima il problema, poi l'idea generale, poi quello che fa butos. Gli estratti sono il codice vero del repository; il percorso sopra ciascuno apre il file su GitHub. Tre puntini significano che alcune righe sono state saltate.

Alla fine di ogni capitolo, **Provalo tu** propone qualcosa da eseguire dentro butos o nel debugger. Il prossimo capitolo spiega come arrivarci.
