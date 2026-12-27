# Il linker dinamico

Il gestore dei file usa GTK, che usa Pango, che usa GLib, che usa la libreria C: più o meno 40 librerie. Se ogni programma ne avesse una copia dentro, il desktop occuperebbe molto più spazio, e correggere un bug in una libreria vorrebbe dire ricompilare tutto. Con le *librerie condivise* la copia è una, su disco e in memoria. Il prezzo è che ogni programma, a ogni avvio, va assemblato.

<Diagram name="dynlink" />

## L'interprete

Un programma dinamico ha scritto dentro il nome del suo linker, e il kernel [li carica entrambi](../processes/exec), poi avvia il *linker*. In butos il linker e la libreria C sono lo stesso file, `/lib/libc.so.1`. La libreria serve sempre, ed è una cosa in meno da trovare.

Parte in una condizione strana. È lui stesso una libreria, caricata a un indirizzo che nessuno conosceva in anticipo, e gli indirizzi al suo interno non sono ancora stati corretti. A correggerli dovrebbe essere lui. La prima funzione deve quindi lavorare senza usare nessuna variabile globale, e senza chiamarne altre nel modo solito, finché non ha sistemato se stessa.

## Caricare

Poi legge dal programma l'elenco delle librerie che gli servono, e mappa ciascuna con `mmap`; ognuna di queste ha il suo elenco. L'ordine è per livelli: prima quelle del programma, poi quelle delle librerie. Le pagine di codice sono gli stessi [frame](../memory/cow-and-mmap) per tutti i processi, e si copia solo quello che viene scritto.

## Le rilocazioni

Una libreria non può sapere dove starà, né dove sta `printf`. Quando è stata compilata, dovunque servisse un indirizzo assoluto, il linker statico ha lasciato un appunto: "in questo punto scrivi l'indirizzo di questo simbolo". Il linker dinamico scorre gli appunti:

```c [userland/libc/src/ldso/dynlink.c]
        case R_386_32:
            *at += value;
            break;
...
        case R_386_GLOB_DAT:
        case R_386_JMP_SLOT:
            *at = value;
            break;
```

`at` è dove scrivere, `value` l'indirizzo trovato cercando il nome in tutte le librerie, in ordine. Vince la prima che ce l'ha. Per questo un programma può definire una propria `malloc`, e le librerie useranno quella.

Per non modificare il codice, che deve restare condiviso, gli indirizzi stanno tutti insieme in una tabella di dati, la GOT, e il codice passa da lì. Le pagine cambiate sono quindi poche.

### Trovare un nome

La sola GTK ha migliaia di simboli. Ogni libreria ha una tabella hash preparata dal compilatore, con davanti un filtro (*Bloom filter*) che con un solo accesso alla memoria risponde "di sicuro non è qui". Con 40 librerie, è la risposta 39 volte su 40.

Molti sistemi rimandano la ricerca di una funzione alla prima chiamata (*lazy binding*). Butos fa tutto subito: l'avvio è un po' più lento, ma un simbolo mancante si scopre immediatamente e non dopo un'ora.

## Durante l'esecuzione

`dlopen` carica una libreria quando il programma la chiede. Funzionano così i plugin del pannello, i formati delle immagini, i temi. `dlclose` non fa niente: scaricare davvero una libreria, quando qualcosa potrebbe ancora avere puntatori al suo interno, è una fonte di guai che non vale la memoria risparmiata.

## Sicurezza

`LD_PRELOAD` fa caricare a un programma una libreria a tua scelta *prima* delle altre. Utile per il debug. Ma se il programma è `su`, che gira come root? Il kernel dice al linker che il programma ha privilegi che l'utente non ha, e il linker ignora quelle variabili. Dimenticarsene ha dato root a chiunque, su più di un sistema.

## Provalo tu

```sh
ldd /bin/ls
ldd /usr/bin/xterm              # se il desktop è installato
ls -l /lib/ld-butos.so.1
```

`ldd` è il linker stesso, chiamato con un altro nome: invece di avviare il programma, stampa cosa avrebbe caricato.

## Sorgenti

`userland/libc/src/ldso/dynlink.c`, `src/proc/exec.c`, `doc/dynlink.md`
