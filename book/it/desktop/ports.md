# Portare il software degli altri

Fin qui, quasi tutto quello che c'è in questo libro è stato scritto per butos. Un desktop no: Xfce, con quello che gli serve, è il lavoro di trent'anni di moltissime persone. Nessuno lo riscrive. Bisogna farlo compilare.

## La ricetta

`ports/port` scarica un pacchetto, lo controlla, applica le patch, lo compila e mette da parte il risultato per l'immagine. Per ogni pacchetto c'è un piccolo file di shell. Per `xterm` bastano poche righe:

```sh [ports/recipes/xterm/recipe]
version=390
url=https://invisible-island.net/archives/xterm/xterm-$version.tgz
sha256=75117c3cc5174a09c425ef106e69404d72f5ef05e03a5da00aaf15792d6f9c0f
deps="libXaw ncurses"
```

I pacchetti sono circa 125, e la maggior parte delle ricette è lunga così. Le patch sono 6, per meno di 400 righe in tutto. È il premio per aver seguito le interfacce degli altri invece di inventarne di nuove.

I sorgenti non sono nel repository: si scaricano, e lo SHA-256 dice che sono proprio quelli.

## Compilare per un'altra macchina

Il compilatore gira su macOS o Linux, i programmi gireranno su butos. Si chiama *cross compilazione*, e molti progetti non ci sono del tutto preparati.

I pacchetti Unix cominciano con `configure`, uno script che esplora il sistema: c'è questa funzione? quanto è grande un puntatore? Lo fa compilando piccoli programmi, e a volte eseguendoli. Qui non si possono eseguire, e lo script deve tirare a indovinare. La ricetta corregge le risposte sbagliate.

Alcuni pacchetti poi compilano uno strumento e *lo usano* per generare il resto dei sorgenti. Lo strumento va fatto per l'host, tutto il resto per butos. La ricetta dice cosa è cosa.

Per tutto questo `ports/port` prepara un finto compilatore, `butos-cc`, uno script intorno a GCC che si comporta come quello di un normale Unix: trova gli header, collega la libreria, sa fare una libreria condivisa.

## "Che sistema sei?"

I programmi lo chiedono, con `#ifdef __linux__` e simili, e butos non è nessuno dei nomi che conoscono. Ci sono tre vie d'uscita:

- **cambiare il programma**, con una patch che aggiunge `__butos__` all'elenco;
- **mentire**, definendo `__linux__`, quando il programma vuole qualcosa che butos fa allo stesso modo, come leggere `/proc`;
- **aggiungere al sistema quello che manca**. La migliore, quando ha senso: serve anche al prossimo.

## Cosa ha chiesto il desktop

Alcune delle cose descritte nelle parti precedenti esistono perché servivano a un port:

| Chi | Cosa |
|---|---|
| server X | `/dev/fb0`, `/dev/input`, `mmap` dei dispositivi |
| GLib | thread, futex |
| GTK | librerie condivise, `dlopen` per temi e formati di immagine |
| D-Bus | sapere chi c'è all'altro capo di un socket |
| Thunar | `inotify`: essere avvisato quando una cartella cambia |
| tutti | link simbolici, che FAT32 non ha: da qui ext2 |

E la velocità. Un programma del desktop carica 40 librerie, e leggerle due byte alla volta richiedeva secondi. Il [DMA](../files/disk-and-cache) è stato scritto per questo.

## Di chi è il bug?

Quando un programma che funziona ovunque qui fallisce, il primo sospettato è il sistema. Il programma è stato provato per decenni, su molte macchine; la nostra parte, con quel programma, mai. Una suite di test controlla ciò a cui hai pensato; i programmi degli altri controllano il resto.

## Provalo tu

Sull'host:

```sh
cat ports/recipes/xclock/recipe
ports/port build xclock     # con tutto quello che gli serve
```

## Sorgenti

`ports/port`, `ports/recipes/xorg-server/recipe`, `doc/ports.md`
