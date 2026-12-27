# TCP

IP consegna i pacchetti quando ci riesce. I programmi vogliono un tubo: i byte che entrano da una parte escono dall'altra, tutti, in ordine. TCP costruisce la seconda cosa sopra la prima, e lo fa senza che nessuno sappia com'è fatta la rete in mezzo. È il file più lungo dello stack di rete, circa 1.600 righe.

## Numeri invece di promesse

L'idea è che ogni byte ha un numero, il *numero di sequenza*. Un segmento dice "questi sono i byte da 1000 a 2459". Chi riceve risponde con una *conferma* (ACK): "ho tutto fino a 2460 escluso". Quello che non viene confermato entro un certo tempo si invia di nuovo. Quello che arriva due volte si riconosce dal numero e si scarta. Quello che arriva in anticipo si tiene da parte finché il buco non si riempie.

I numeri partono da un valore casuale e, avendo 32 bit, dopo 4 GiB ricominciano da 0. Confrontarli quindi non è banale: 5 viene prima o dopo 4 miliardi?

```c [src/net/tcp.c]
#define SEQ_LT(a, b)    ((int32_t) ((a) - (b)) < 0)
#define SEQ_LEQ(a, b)   ((int32_t) ((a) - (b)) <= 0)
#define SEQ_GT(a, b)    SEQ_LT(b, a)
#define SEQ_GEQ(a, b)   SEQ_LEQ(b, a)
```

La differenza si prende come numero con segno: decide la strada più corta lungo il cerchio.

## Aprire e chiudere

Entrambe le parti devono conoscere il numero iniziale dell'altra. Servono tre segmenti: SYN ("parto da X"), SYN+ACK ("ho ricevuto X, parto da Y"), ACK ("ho ricevuto Y").

Chiudere è peggio, perché ogni direzione si chiude per conto suo, e perché l'ultima conferma può perdersi senza che nessuno se ne accorga. Chi ha chiuso per primo resta un minuto nello stato `TIME_WAIT`, per rispondere di nuovo se serve. Ecco perché un server riavviato a volte trova la sua porta "in uso".

Per lo stesso motivo, nel kernel una connessione non è proprietà di un socket. Quando un programma esce, i suoi ultimi dati devono ancora essere consegnati: `struct tcpcb` va avanti senza di lui.

## Quanto aspettare

Dopo quanto un segmento è perso? In una rete locale un millisecondo è molto; via satellite, mezzo secondo è normale. TCP misura: annota l'istante di un segmento e quello della sua conferma, e tiene la media e quanto varia.

```c [src/net/tcp.c]
    tp->rto = (uint32_t) MIN(MAX((tp->srtt >> 3) + tp->rttvar, RTO_MIN), RTO_MAX);
```

La media più un multiplo della variazione. Una rete regolare ottiene un timeout stretto, una irregolare uno più paziente. Se il timer scatta, l'attesa successiva raddoppia.

C'è un segnale più rapido. Se manca un segmento e arrivano i successivi, chi riceve continua a ripetere la stessa conferma. Alla terza ripetizione il mittente capisce, e reinvia quello mancante senza aspettare il timer (*fast retransmit*).

## Non troppo in fretta

Due limiti decidono quanto si può inviare prima di avere una risposta.

La **finestra** è di chi riceve: "ho posto per tanti byte". Protegge un programma lento da uno veloce. Se va a zero il mittente si ferma, e ogni tanto manda una sonda, nel caso che la notizia della riapertura si sia persa.

La **finestra di congestione** è della rete, che non può dire niente. Il mittente va a intuito. Parte con dieci segmenti, raddoppia a ogni andata e ritorno, poi prosegue piano. Un segmento perso significa che qualche router è pieno: la finestra si dimezza, e la salita ricomincia. Nel 1986 Internet collassò perché nessuno lo faceva. L'algoritmo si chiama NewReno, ed è una regola di cortesia che tutti seguono.

## Segmenti piccoli

Scrivere in una shell remota manda un byte alla volta, ognuno con 40 byte di intestazioni. L'*algoritmo di Nagle* aspetta: se c'è ancora qualcosa di non confermato, i pezzi piccoli si raccolgono. I programmi che hanno fretta possono spegnerlo (`TCP_NODELAY`).

## Cosa manca

Il campo della finestra ha 16 bit: 64 KiB al massimo, a meno che le due parti concordino un moltiplicatore, cosa che butos non fa. Su una connessione veloce e lontana questo limita la velocità: con 100 ms di andata e ritorno, 640 KB al secondo. Mancano anche le conferme selettive (SACK); quando si perdono molti segmenti insieme, il recupero è più lento.

## Provalo tu

Trasferiamo un file su una rete che perde il 10% dei pacchetti:

```sh
head -c 1000000 /dev/urandom > /tmp/a; cksum < /tmp/a
ifconfig lo netem 10 0
cp /tmp/a /var/www/a; httpd
time wget -q -O /tmp/b http://127.0.0.1/a; cksum < /tmp/b
cat /proc/net/tcp
ifconfig lo netem 0 0; rm /var/www/a
```

Le somme sono uguali. Nell'elenco delle connessioni c'è quella appena chiusa, in `TIME_WAIT`. Riprova con altre percentuali, e guarda il tempo.

## Sorgenti

`src/net/tcp.c`, `src/net/ring.c`, `src/proc/timer.c`
