# Il desktop Xfce

Un desktop non è un programma. Sono una dozzina, che si accordano su chi fa cosa. Xfce è uno dei più leggeri tra quelli completi, e la versione 4.12 è l'ultima costruita su GTK 2, più piccola e con meno esigenze di chi l'ha seguita.

<Shot src="xfce.png" alt="Il desktop Xfce con il pannello, le icone e un terminale aperto">Xfce 4.12 su butos.</Shot>

## Chi fa cosa

| Programma | Compito |
|---|---|
| `xfce4-session` | avvia gli altri, ricorda cosa era aperto |
| `xfwm4` | finestre: bordi, spostamenti, spazi di lavoro, ombre |
| `xfce4-panel` | la barra: menu, elenco delle finestre, orologio |
| `xfdesktop` | sfondo e icone |
| `xfsettingsd` | applica le impostazioni: tema, caratteri, tastiera |
| `thunar` | file |

Se uno di loro va in crash, gli altri proseguono. Tra loro parlano attraverso *D-Bus*, un demone che porta messaggi: "questa impostazione è cambiata", "apri questa cartella". Le impostazioni le tiene un altro demone ancora, `xfconfd`. Quando cambi tema, tutti i programmi aperti cambiano insieme, perché ricevono il messaggio.

## La catena dietro un pulsante

Sotto un programma del desktop c'è una pila di librerie, e aiuta sapere a cosa serve ciascuna:

- **GLib**: liste, stringhe, il ciclo degli eventi. Quello che la libreria C non ha;
- **Cairo**: disegna linee, curve e immagini;
- **FreeType**, **HarfBuzz**, **Pango**: da un file di caratteri a una forma, da un carattere alla forma giusta, da un testo alle righe;
- **GTK**: pulsanti, menu, finestre;
- **libxfce4ui** e altre: quello che i programmi di Xfce hanno in comune.

In fondo a tutto questo, un rettangolo di pixel per il [server](x11).

## Applicazioni

<Shot src="netsurf.png" alt="Il browser NetSurf che mostra una pagina web">NetSurf, il browser: HTML, CSS e HTTPS, quasi niente JavaScript.</Shot>

Ci sono un browser (NetSurf), un client di posta (Sylpheed), un editor di testo (Mousepad), un visualizzatore di immagini (Ristretto), un gestore di archivi (Xarchiver), un calendario, una calcolatrice, un gestore dei processi. La pagina qui sopra ha attraversato ogni parte di questo libro: DNS, TCP, TLS, file system, linker dinamico, memoria condivisa, framebuffer.

<Shot src="thunar.png" alt="Thunar, il gestore dei file, sulla radice del file system">Thunar. Se si crea un file dalla shell, qui compare da solo.</Shot>

Quest'ultima cosa usa `inotify`. Un programma chiede al kernel di essere avvisato su una cartella, e riceve un descrittore da cui leggere; ogni operazione del [VFS](../files/vfs) che cambia qualcosa ci lascia un evento. Senza, il gestore dei file dovrebbe rileggere la cartella ogni secondo.

<Shot src="mousepad.png" alt="Mousepad con un file sorgente C aperto">Mousepad, con lo stesso file compilato nella console. Avverte che sei root.</Shot>

Non tutto qui viene da fuori. L'[editor della console](../devices/terminals) ha una versione a finestra, `gtexted`: un migliaio di righe sopra GTK, mentre il codice che colora C, shell e assembly è lo stesso file per entrambi. Tutti e due possono aprire un terminale sotto il testo. La versione per la console ha dovuto portarsi il suo: uno [pseudo terminale](../devices/terminals) con una shell a un capo e un piccolo emulatore all'altro.

<Shot src="gtexted.png" alt="gtexted, l'editor di butos a finestra, con un file sorgente C sopra e un terminale sotto">`gtexted`, l'editor di butos a finestra: sopra il programma, sotto la sua compilazione e l'esecuzione.</Shot>

## Si può usare?

Nell'emulatore, su un computer recente: sì, senza fretta. Se spostare le finestre è lento, conviene spegnere il compositor. Quello che manca davvero sono le cose che hanno bisogno di driver (audio, chiavette USB) o di un browser moderno: gran parte del web di oggi è fatta di JavaScript.

E c'è la questione dell'età. GTK 2 e i programmi costruiti sopra non ricevono più correzioni. Per un sistema da studiare va bene; non è il posto per il tuo conto in banca.

## Il punto

Chi ha scritto questi programmi non aveva in mente butos. Ha scritto per un'interfaccia, POSIX e qualche convenzione di Linux, e chi realizza l'interfaccia ottiene i programmi. È lo stesso motivo per cui questo libro è cominciato con 512 byte caricati dal BIOS: ogni strato conosce solo quello sotto, e non chiede com'è fatto.

## Provalo tu

Dopo `make xfce` sull'host:

```sh
startxfce4
```

Apri un terminale e Thunar sulla stessa cartella, fianco a fianco, e prova `touch new; mkdir dir; rm new`.

Come root lo schermo non si può bloccare, e in generale un desktop da root è una cattiva idea. Per un utente normale: `adduser tina; usermod -a -G video,input tina`.

## Sorgenti

`ports/recipes/xfce/recipe`, `doc/xfce.md`, `src/fs/inotify.c`
