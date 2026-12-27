# Il file system virtuale

`cat` sa stampare un file del disco, uno di una partizione in un altro formato, `/proc/meminfo`, che non è memorizzato da nessuna parte, o `/dev/tty`, che è una tastiera. In tutti i casi è lo stesso programma. Lo strato che li rende uguali è il *file system virtuale*, VFS.

<Diagram name="files" />

## I vnode

Ogni file in uso è rappresentato in memoria da una `struct vnode`: tipo, permessi, proprietario, e un puntatore a una tabella di funzioni.

```c [src/fs/vfs.h]
struct vnode_ops {
    /* dir: find name (never "." or "..", except ".." on a non-root directory),
       *out gets a new reference */
    int (*lookup)(struct vnode *dir, const char *name, struct vnode **out);
    int (*create)(struct vnode *dir, const char *name, mode_t mode, struct vnode **out);
...
    ssize_t (*read)(struct vnode *vp, struct file *f, void *buf, size_t n, off_t off);
    ssize_t (*write)(struct vnode *vp, struct file *f, const void *buf, size_t n, off_t off);
```

È ciò che altri linguaggi chiamano interfaccia, fatta a mano in C. Ogni file system riempie la tabella con le proprie funzioni, e il resto del kernel chiama `vp->ops->read` senza sapere chi risponderà.

C'è al massimo un vnode per file, qualunque sia il numero di programmi che lo hanno aperto. Tutti vedono la stessa dimensione e gli stessi permessi, che si aggiornano in un posto solo.

## Da un percorso a un vnode

`namei` ("name to inode", il nome che ha dagli anni '70) percorre il cammino un componente alla volta:

1. Parte dalla radice se il percorso comincia con `/`, altrimenti dalla cartella di lavoro.
2. Prende il prossimo nome. Questa è una cartella? L'utente può attraversarla?
3. Chiede al file system di cercare il nome, con `lookup`.
4. Se il risultato è un link simbolico, mette il suo testo al posto del nome e prosegue da lì.
5. Se sopra c'è montato un altro file system, passa alla radice di quello.
6. Ripete fino alla fine.

Ogni passo ha le sue trappole. I link possono formare un cerchio, quindi dopo 16 la risposta è `ELOOP`. E ce n'è una, nel passo 4, che con i percorsi non c'entra:

```c [src/fs/namei.c]
            /* In a directory like /tmp, a link of somebody else is likely a trap */
            if ((dir->mode & (S_ISVTX | S_IWOTH)) == (S_ISVTX | S_IWOTH) &&
                vp->uid != current->cred.euid && vp->uid != dir->uid) {
                err = -EACCES;
                break;
            }
```

In `/tmp` chiunque può scrivere. Un utente potrebbe metterci un link con il nome del file temporaneo di qualche programma di root, che punta a `/etc/passwd`: root lo sovrascriverebbe senza accorgersene. Rifiutare di seguire link simili ferma tutta la famiglia di trucchi.

## Tre livelli

Cos'è dunque un file descriptor? Ci sono tre cose, una dopo l'altra:

- il **descrittore**, un piccolo numero, indice in una tabella del processo;
- il **file aperto**, `struct file`: la posizione corrente, le opzioni date a `open`;
- il **vnode**, il file.

Il livello di mezzo spiega alcuni fatti curiosi di Unix. Dopo una `fork`, padre e figlio hanno tabelle diverse che puntano agli *stessi* file aperti, quindi condividono la posizione: per questo due comandi in `(echo a; echo b) > f` non si sovrascrivono. Due `open` separate dello stesso file hanno posizioni separate.

Non tutto ciò che è aperto è un file con un nome. Pipe e socket sono una `struct file` con funzioni proprie e nessun vnode.

## I permessi in un posto solo

Proprietario, gruppo, altri; lettura, scrittura, esecuzione. Le regole le controlla il VFS, mai i file system, che si fidano di chi li chiama. Un file system nuovo non può sbagliarle.

Cancellare un file sorprende molti: serve il permesso di scrivere nella *cartella*, non sul file. Stai cambiando l'elenco dei nomi. In `/tmp`, dove tutti possono scrivere, il bit "sticky" aggiunge che solo il proprietario può togliere un file.

## File senza nome

`unlink` toglie il nome. Se un programma ha il file aperto, il vnode resta, con i suoi dati, finché l'ultimo non lo chiude. Un programma può quindi creare un file temporaneo, cancellarlo subito e continuare a usarlo: qualunque cosa accada, non resterà in giro.

## Provalo tu

```sh
mount
(echo a; echo b) > /tmp/f; cat /tmp/f
exec 3< /tmp/f; rm /tmp/f; ls -l /proc/$$/fd; cat <&3; exec 3<&-
ln -s /tmp/l2 /tmp/l1; ln -s /tmp/l1 /tmp/l2; cat /tmp/l1
```

La terza riga legge un file che non ha più un nome.

## Sorgenti

`src/fs/vfs.c`, `src/fs/vfs.h`, `src/fs/namei.c`, `src/fs/file.c`
