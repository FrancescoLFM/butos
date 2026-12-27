# Init, utenti e permessi

Il kernel avvia un solo programma, `/sbin/init`, e gli dà il numero 1. Tutti gli altri discendono da lui. Questo capitolo segue quello che succede tra l'ultima riga stampata dal kernel e il momento in cui puoi scrivere un comando, e chi decide cosa puoi fare.

## Il processo 1

`init` è breve:

1. apre la console, così i suoi figli hanno dove scrivere;
2. esegue `/etc/rc`, uno script di shell: indirizzo di rete, cartelle temporanee;
3. avvia `/bin/login` sulla console e, quando finisce, lo avvia di nuovo. Per sempre.

Ha anche un compito che nessun altro può svolgere: adotta i processi rimasti senza padre, e ne ritira lo [stato di uscita](../processes/scheduler). Se il processo 1 finisse, il kernel si fermerebbe: non resterebbe nessuno per avviare qualcosa.

`poweroff` è una richiesta a `init`, che riceve un segnale. Chiede a tutti di terminare, aspetta un paio di secondi, uccide chi è rimasto, fa scrivere le cache del disco e chiama il kernel.

## Chi sei

Per il kernel un utente è un numero. I nomi sono in un file di testo, `/etc/passwd`, che il kernel non legge mai. Il numero 0 è `root`, e per lui non vale nessun controllo.

`login` gira come root. Chiede nome e password, controlla, e poi rinuncia a essere root:

```text
setgid(gruppo); initgroups(nome, gruppo); setuid(utente); exec(shell)
```

L'ordine è importante: dopo `setuid` non ha più il diritto di cambiare i gruppi. Da lì in poi, tutti i processi avviati da quella shell hanno quel numero, per eredità. Non si torna indietro.

## Le password

`/etc/shadow` non contiene le password ma il loro *hash*, il risultato di una funzione che non si può invertire. Per controllare una password la si ricalcola e si confronta. La funzione è lenta di proposito: 5.000 giri di SHA-512, così provare un dizionario di parole richiede tempo. Accanto c'è un *sale* casuale, diverso per ognuno, così due password uguali hanno hash diversi.

## Diventare root per un momento

Un utente normale deve poter cambiare la propria password, che è in un file che solo root può toccare. La soluzione di Unix è un bit nei permessi, *set-user-ID*: chiunque esegua quel programma, il processo prende l'identità del proprietario del programma.

```text [scripts/perms.table]
# Programs that need to be root whoever runs them
4755 root root /bin/su
4755 root root /usr/bin/sudo
4755 root root /usr/bin/passwd
4755 root root /bin/ping
```

È potente e pericoloso. Questi programmi li avvia qualcuno che può essere ostile, che ne sceglie gli argomenti, l'ambiente, i file aperti. E se li avvia con il descrittore 2 chiuso? Il primo file che aprono diventa il numero 2, e un messaggio di errore ci finirebbe dentro. Quel file potrebbe essere `/etc/shadow`. Quindi la libreria, per questi programmi, si assicura prima di tutto che 0, 1 e 2 siano aperti.

Per questo sono pochi, e quelli che possono lasciare i privilegi lo fanno subito: `ping` apre il suo socket e torna a essere un utente qualunque.

## Il controllo

Alla fine tutto si riduce a questa funzione, che il [VFS](../files/vfs) chiama prima di ogni operazione:

```c [src/fs/vfs.c]
    if (c->euid == 0)
        return (mask & X_OK) && !S_ISDIR(vp->mode) && !(vp->mode & 0111) ? -EACCES : 0;
    if (c->euid == vp->uid)
        bits >>= 6;
    else if (in_group(vp->gid))
        bits >>= 3;

    return (bits & (mode_t) mask) == (mode_t) mask ? 0 : -EACCES;
```

Nota l'`else`. Se sei il proprietario contano solo i bit del proprietario, anche se quelli del gruppo ti darebbero di più. Un file con modo `0077` può leggerlo chiunque tranne il suo proprietario.

## Limiti

Root è tutto o niente: non ci sono privilegi più fini, come in Linux. Non ci sono quote né limiti alle risorse: un utente può riempire la memoria o creare processi fino a bloccare il sistema. E sul disco non c'è niente di cifrato: chi ha l'immagine ha tutto.

## Provalo tu

```sh
adduser tina
su - tina
id; cat /etc/shadow; ls -l /etc/shadow /bin/su
exit
```

## Sorgenti

`userland/init/init.c`, `rootfs/etc/rc`, `userland/auth/login/login.c`, `src/proc/cred.c`, `doc/users.md`
