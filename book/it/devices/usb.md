# USB

Il connettore della tastiera dei vecchi PC aveva una linea di interrupt e un registro da leggere. Con USB, per sapere che è stato premuto un tasto servono un driver per il controller, uno per il bus, uno per la tastiera; servono DMA, negoziazione, timeout. È il prezzo per collegare qualsiasi cosa, in qualsiasi momento. Qui sono circa 4.700 righe.

<Diagram name="usb" />

## Il bus

USB è un albero. Alla radice c'è un *controller* nel computer; gli *hub* moltiplicano le porte; alle estremità ci sono i dispositivi. I dispositivi non parlano mai per primi: il controller chiede, loro rispondono. Anche "è stato premuto un tasto" è la risposta a una domanda fatta ogni pochi millisecondi. A farla è il controller, da solo, leggendo liste che il driver ha preparato in memoria.

Ogni dispositivo ha degli *endpoint* numerati, come porte. La porta 0 c'è su tutti e serve per domande e comandi. Una tastiera ne ha un'altra, da cui escono i rapporti sui tasti.

## Quattro controller

In vent'anni ci sono stati quattro standard per il controller: UHCI e OHCI per USB 1, EHCI per USB 2, xHCI per USB 3. Fanno le stesse cose con strutture dati completamente diverse. In butos ognuno è un file che riempie una tabella di operazioni:

```c [src/drivers/usb/usb.h]
struct usb_hc_ops {
    const char *name;
    /* PORT_*, forgetting that it had changed */
    int (*port_status)(struct usb_hc *, int port);
```

È lo stesso metodo dei [file system](../files/vfs). Tutto quello che sta sopra non sa quale controller sta usando.

I quattro differiscono anche per chi fa il lavoro. Con UHCI il driver deve organizzare ogni millisecondo del bus. Un xHCI conosce dispositivi, hub e velocità, e riceve comandi come "assegna un indirizzo a questo dispositivo".

## Conoscere un dispositivo

Cosa succede quando colleghi una tastiera:

1. La porta segnala un cambiamento. Il driver la resetta, e così scopre la velocità.
2. Il dispositivo risponde all'indirizzo 0, dove stanno tutti quelli nuovi. Riceve un numero libero.
3. Gli si chiede chi è: produttore, modello, e l'elenco delle sue *interfacce*.
4. Per ogni interfaccia, il kernel cerca un driver che la voglia.
5. Il driver apre l'endpoint e i rapporti cominciano ad arrivare.

Tra un passo e l'altro bisogna aspettare, a volte decine di millisecondi. Il gestore di un interrupt non può dormire. Per questo c'è un *thread del kernel*, `usb`: un thread come gli altri, senza un processo intorno e che non va mai in modalità utente. Gli interrupt prendono nota e lo svegliano; lui fa tutto ciò che richiede tempo. Dato che è solo, non c'è nessuno con cui litigare per i dati.

## Un dispositivo che si descrive

Un rapporto del mouse sono pochi byte. Quale è la rotellina? Dipende dal modello. Lo dice il dispositivo: su richiesta fornisce un *report descriptor*, un piccolo programma in un linguaggio tutto suo che dice "tre pulsanti da un bit, cinque bit di riempimento, poi X e Y da 8 bit, da -127 a 127".

`hid.c` lo interpreta. Butos può usare una tavoletta grafica senza averne mai sentito parlare, perché è stata lei a dire "posizione assoluta, da 0 a 32767". Molti sistemi semplici saltano questa parte e chiedono ai dispositivi di usare il formato fisso pensato per il BIOS, che non ha né rotellina né tavolette.

## I dischi

Una chiavetta USB ha altre due porte, una per direzione, per i trasferimenti *bulk*: grandi quantità di dati, senza promesse su quando. Quello che ci passa è una conversazione in tre passi, sempre gli stessi. Il kernel manda un pacchetto di 31 byte con un comando ("leggi 128 settori dal numero 4096"), i dati vanno in un verso o nell'altro, la chiavetta risponde con 13 byte che dicono com'è andata. I comandi sono quelli di SCSI, i dischi dei server degli anni '80.

C'era una difficoltà. In butos [i file system non dormono mai](../files/disk-and-cache), mentre nell'USB dormono tutti. Quindi i dischi non usano il thread: chi chiede un settore continua a guardare il controller finché i dati non ci sono. E siccome il thread può essere addormentato a metà di una richiesta allo stesso controller, ogni driver tiene due copie di tutto: una per chi dorme, una per chi non può.

Butos può partire da una chiavetta. Il kernel deve ritrovare da solo il disco da cui il BIOS lo ha letto: conserva il primo settore, che contiene una firma, e lo confronta con quello di ogni disco che si presenta. Se nessuno corrisponde si ferma, invece di scrivere su un disco che appartiene a un altro sistema.

## Limiti

Funzionano solo tastiere, mouse, tavolette, dischi e hub. E quasi tutto è stato provato solo in QEMU, su sette controller emulati. L'unico computer vero, finora, è un vecchio ThinkPad, che parte da una chiavetta. Alcune parti, come i dispositivi a bassa velocità e il togliere il controller al BIOS, sono state scritte seguendo le specifiche, e nessun test le copre. `doc/usb.md` dice quali.

## Provalo tu

```sh
make run USB=xhci
```

e dentro:

```sh
cat /proc/usb
dmesg | grep usb
```

Tastiera e puntatore sono ora dispositivi USB. `make test-usb` prova tutti i controller, collegando e staccando dispositivi dall'esterno; ci mette circa un minuto.

## Sorgenti

`src/drivers/usb/usb.c`, `src/drivers/usb/hid.c`, `src/drivers/usb/xhci.c`, `src/drivers/usb/uhci.c`, `doc/usb.md`
