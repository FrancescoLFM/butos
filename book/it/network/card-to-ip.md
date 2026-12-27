# Dalla scheda a IP

Una rete trasporta pacchetti: fino a 1500 byte, che possono arrivare o no, in ordine o no. Tutto il resto, dalla pagina web alla shell remota, è costruito dal software. Si parte dal basso.

<Diagram name="network" />

## La scheda

Il driver è per l'Intel 8254x (`e1000`), che QEMU emula. Come il disco, la scheda legge e scrive la memoria da sola. Il punto d'incontro è un *anello*: un array di 128 descrittori, usato in cerchio, ognuno con l'indirizzo di un buffer.

Per ricevere, il driver riempie l'anello di buffer vuoti. La scheda ci scrive i pacchetti man mano che arrivano, segna il descrittore e solleva un interrupt. Per inviare, il contrario:

```c [src/drivers/e1000.c]
    d->cmd = TXD_EOP | TXD_IFCS | TXD_RS;
    e->tx_next = (e->tx_next + 1) % TX_DESCS;
    __asm__ __volatile__ ("" : : : "memory");
    wr(e, TDT, e->tx_next);
```

La terza riga non fa niente, apposta: vieta al compilatore di spostare le scritture del descrittore dopo l'ultima, che dice alla scheda "arriva fin qui". Se l'ordine cambiasse, la scheda invierebbe un descrittore non ancora scritto.

E se l'anello è pieno? Il pacchetto si butta. In una rete è permesso, e chi sta sopra lo sa.

## Ethernet e ARP

In una rete locale le schede si riconoscono da un numero di 48 bit. Noi conosciamo l'indirizzo IP di chi cerchiamo. Qualcuno deve sapere la corrispondenza: si chiede a tutti, *chi ha 10.0.2.2?*, e risponde l'interessato. È il protocollo ARP.

Le risposte restano in una tabella. Mentre se ne aspetta una, i pacchetti per quell'indirizzo stanno in una coda, corta: se si riempie, se ne va il più vecchio.

## IP

IP porta i pacchetti da una rete a un'altra. Butos fa solo la parte del punto di arrivo, non quella del router: ciò che non è per lui viene scartato.

Per inviare deve decidere *dove*. Se la destinazione è nella stessa rete, il pacchetto va diretto; altrimenti al *gateway*, che ci penserà lui. La regola generale è la *tabella di routing*, dove vince la voce più specifica:

```c [src/net/ip.c]
        if (path->ifp == NULL || ntohl(r->mask) > best) {
            best = ntohl(r->mask);
            path->ifp = r->ifp;
            path->nexthop = r->gw ? r->gw : dst;
            path->broadcast = 0;
        }
```

IP sa anche tagliare un pacchetto troppo grande e rimetterlo insieme dall'altra parte. E controlla una somma dell'intestazione, per scartare quello che si è rovinato per strada.

## Un pacchetto dentro l'altro

Ogni strato aggiunge la sua intestazione *prima* dei dati. Copiare tutto a ogni strato sarebbe uno spreco. Il buffer di un pacchetto, `struct pbuf`, nasce con 128 byte liberi all'inizio; aggiungere un'intestazione è spostare indietro un puntatore. In ricezione lo stesso puntatore va avanti.

```text
invio:      [ libero ......... | dati ]
TCP:        [ libero ... | TCP | dati ]
IP:         [ lib. . | IP | TCP | dati ]
Ethernet:   [ Eth | IP | TCP | dati ]
```

## Parlare con se stessi

`127.0.0.1` è questa macchina. Il pacchetto scende fino a IP e risale, senza una scheda. C'è una trappola: se la trasmissione chiamasse direttamente la ricezione, un segmento TCP genererebbe una conferma, che genererebbe dati, una funzione dentro l'altra fino a esaurire lo stack. Quindi i pacchetti per noi stessi vanno in una coda, che si svuota quando nessuno è a metà di qualcosa.

Tutto lo stack di rete gira con gli interrupt disattivati. È la forma più semplice di lock su una macchina con un processore, e i pacchetti sono piccoli. Un sistema con più processori avrebbe bisogno di tutt'altro.

## Avere un indirizzo

All'avvio `dhcpc` chiede alla rete un indirizzo, un gateway e un server dei nomi. È un programma qualunque, non una parte del kernel. Usa un socket come gli altri e poi configura l'interfaccia con `ioctl`.

## Provalo tu

```sh
ifconfig; route
ping -c 3 10.0.2.2; cat /proc/net/arp
ifconfig lo netem 30 0; ping -c 10 127.0.0.1; ifconfig lo netem 0 0
```

L'ultima riga è uno strumento per i test: fa perdere apposta all'interfaccia il 30% dei pacchetti. Fallisce circa metà dei ping, perché a perdersi può essere la domanda o la risposta. Tornerà utile nel [prossimo capitolo](tcp).

## Sorgenti

`src/drivers/e1000.c`, `src/net/ether.c`, `src/net/ip.c`, `src/net/pbuf.h`, `src/net/net.h`, `userland/net/dhcpc/dhcpc.c`
