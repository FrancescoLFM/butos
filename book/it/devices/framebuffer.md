# Il framebuffer

All'accensione un PC ha uno schermo di testo: 80 colonne, 25 righe, due byte per cella, e le lettere le disegna la scheda video. Per finestre e immagini servono i pixel.

Un *framebuffer* è un pezzo di memoria in cui ogni pixel è un numero, il suo colore. Scrivici e il punto si accende. Tutta la grafica, qualunque libreria ci sia sopra, finisce così:

```c [src/drivers/video/fbcon.c]
        for (int i = 0; i < GLYPH_W; i++, bits <<= 1)
            out[i] = (bits & 0x80) ? fg : bg;
```

Questa è una riga di una lettera, otto pixel. La lettera è una piccola bitmap presa dalla ROM della scheda video, la stessa che usa in modalità testo.

## Trovare la scheda

Impostare la risoluzione è la parte difficile, perché ogni produttore lo fa a modo suo. Butos ha due driver dietro un'interfaccia sola:

- `bga.c`, per la scheda virtuale di QEMU, Bochs e VirtualBox. Ha pochi registri: larghezza, altezza, profondità, acceso. Va bene qualsiasi dimensione;
- `vbe.c`, per tutte le altre, attraverso il BIOS.

Il secondo merita un racconto. Il BIOS di ogni scheda video sa cambiare risoluzione, con un'interfaccia chiamata VESA. Ma il BIOS è codice a 16 bit, e il kernel [ha lasciato quel mondo](../power-on/higher-half) all'avvio. Quindi ci torna: spegne interrupt e paginazione, rientra in modalità reale, esegue un `int 0x10`, e rifà tutto al contrario. Mentre succede non c'è protezione della memoria, non c'è kernel, non c'è niente. Si fa solo per leggere l'elenco delle modalità e per impostarne una.

È lento e poco elegante, e permette a butos di mostrare la grafica su schede di cui non sa nulla.

## Scrivere in fretta

La memoria di un dispositivo non è come l'altra: il processore non deve tenerne una copia nella cache, altrimenti lo schermo non cambierebbe. Ma scrivere pixel uno a uno senza cache è lentissimo.

Esiste un tipo di memoria intermedio, *write-combining*: le scritture si raccolgono in un piccolo buffer e partono a blocchi di 64 byte. Il kernel lo chiede con un bit nella page table, dopo aver preparato un registro del processore chiamato PAT. Leggere, invece, resta lento. La regola per chi disegna è: componi altrove, poi copia in ordine, e non leggere mai dallo schermo.

## Dato ai programmi

`/dev/fb0` parla la lingua di Linux: `ioctl` per sapere larghezza, altezza e formato dei pixel, e `mmap` per avere la memoria. La [regione](../memory/address-spaces) che ne risulta è di un tipo speciale: le sue pagine non sono RAM, nessuno deve contarle né liberarle.

Un programma che disegna deve prima chiedere alla console di smettere, con `KDSETMODE`. Altrimenti sarebbero in due sullo stesso schermo. Se poi quel programma va in crash, chi restituisce lo schermo? Il kernel, quando si chiude l'ultimo descrittore di `/dev/fb0`. Lo fa anche un panic, altrimenti il messaggio verrebbe stampato dove nessuno può vederlo.

## Cambiare al volo

`fbset 1280x800` cambia la risoluzione di un sistema in funzione. La console riceve una nuova griglia, e il programma in primo piano un segnale, `SIGWINCH`: "la finestra ha un'altra dimensione". È la stessa cosa che succede quando ridimensioni la finestra di un terminale, e gli stessi programmi sanno cosa fare.

## Limiti

Nessuna accelerazione: ogni pixel lo calcola il processore. Nessuna attesa del ritorno verticale, quindi un'animazione veloce può mostrare uno strappo. Una scheda alla volta.

## Provalo tu

```sh
fbset -l                    # le modalità
fbset 800x600; stty size
fbset 1024x768
fbset -t                    # immagine di prova
head -c 200000 /dev/urandom > /dev/fb0; clear
```

L'ultima riga scrive numeri casuali sulle prime righe dello schermo. In fondo, tutto è un file.

## Sorgenti

`src/drivers/video/fb.c`, `src/drivers/video/bga.c`, `src/drivers/video/vbe.c`, `src/drivers/video/fbcon.c`, `src/arch/bios.c`, `doc/video.md`
