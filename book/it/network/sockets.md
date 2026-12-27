# Socket, nomi e TLS

Lo stack di rete è nel kernel; i programmi sono fuori. In mezzo c'è il *socket*, un file aperto con qualche funzione in più. L'ha inventato Berkeley nel 1983, e nessuno l'ha sostituito.

## Un socket è un file

`socket()` ritorna un file descriptor. Una volta connesso, `read` e `write` funzionano come su qualsiasi file: la shell ci può redirigere, un figlio lo eredita. `telnetd` è quasi solo questo: accetta una connessione e avvia `login`.

Dentro, come altrove nel kernel, c'è una tabella di funzioni, una per protocollo. La parte comune si occupa di ciò che è uguale per tutti: opzioni, timeout, attese.

```c [src/net/socket.h]
struct socket {
    int domain, type, protocol;
    const struct sock_ops *ops;
    void *pcb;
    struct file *file;          /* open file it is behind, NULL before accept */
    int err;                    /* pending asynchronous error (positive errno) */
```

Il campo dell'errore dice qualcosa delle reti: gli errori arrivano tardi. Una `write` riuscita dice solo che i dati sono stati presi in carico. Se l'altra parte sparisce, lo scopri alla chiamata *successiva*.

## Aspettarne tanti

Un server ha cento connessioni, e non sa quale parlerà per prima. Una `read` su una di loro lo bloccherebbe. `poll` prende un elenco di descrittori e ritorna quando almeno uno è pronto.

In butos tutti quelli che sono in `poll` dormono sulla stessa coda. Quando cambia qualcosa, ovunque, si svegliano tutti, guardano i propri file, e tornano a dormire se non c'è niente. Con molti processi è uno spreco. Con le poche decine di un desktop non si nota.

## Socket locali

Due programmi sulla stessa macchina possono usare un socket senza rete: `AF_UNIX`. L'indirizzo è un percorso, come `/tmp/.X11-unix/X0`, dove ascolta il server X. I byte vanno da un buffer all'altro, senza intestazioni né conferme.

Sanno fare qualcosa in più: inviare un *file aperto*. Un processo scrive un descrittore nel messaggio, l'altro ne riceve uno suo sullo stesso file. Così un programma privilegiato può aprire qualcosa e passarlo a uno che non potrebbe.

Questo crea un problema curioso. Un socket si può inviare attraverso un altro socket, persino attraverso se stesso. Se poi tutti chiudono tutto, restano socket che nessuno può raggiungere ma che si tengono in vita a vicenda. Contare i riferimenti non basta: il kernel deve cercare i cicli, partendo dai file davvero aperti e segnando dove portano. In `src/net/unix.c` c'è un piccolo garbage collector.

## I nomi

Le reti lavorano con i numeri, le persone con i nomi. Cercare `example.com` è compito della libreria C, non del kernel. `getaddrinfo` guarda in `/etc/hosts`, poi manda una domanda via UDP al server scritto in `/etc/resolv.conf`. Le risposte hanno un formato compatto in cui i nomi possono rimandare ad altri nomi; un server malevolo potrebbe farne un cerchio, e chi le legge conta i salti.

Solo IPv4.

## I segreti

Con HTTP, chi sta in mezzo legge e cambia quello che vuole. TLS dà tre cose: nessuno legge, nessuno altera, e dall'altra parte c'è davvero chi volevamo.

Butos usa Mbed TLS, una libreria scritta da altri: la crittografia non è il posto in cui essere originali. Di nostro c'è quello che le sta intorno:

- i **numeri casuali**, dal [generatore del kernel](../files/synthetic). Se fossero prevedibili, tutto il resto sarebbe inutile;
- l'**ora**: i certificati hanno una scadenza, quindi l'orologio deve essere giusto;
- l'**elenco delle autorità** di cui ci fidiamo, in `/etc/ssl/cert.pem`. È quello di Mozilla;
- **rifiutare**. Se il certificato non va bene, `wget` si ferma prima di inviare qualsiasi cosa.

Non si controlla la revoca: un certificato ritirato dalla sua autorità prima della scadenza viene ancora accettato.

## Provalo tu

```sh
host example.com
wget -O - http://example.com/ | head -5
wget -O /dev/null https://example.com/; echo "status $?"
ls -l /proc/self/fd < /dev/null | cat
```

Nell'ultima riga, `pipe:` è un file aperto senza nome; un socket si presenta allo stesso modo.

Un server web raggiungibile dal tuo computer: avvia butos con `make run FWD="tcp:127.0.0.1:8080-:80"`, poi scrivi `httpd` come root e apri `http://127.0.0.1:8080/`.

## Sorgenti

`src/net/socket.c`, `src/net/socket.h`, `src/net/unix.c`, `userland/libc/src/net/resolv.c`, `userland/net/wget/tls.c`, `doc/tls.md`
