# FAT32

FAT è stato progettato per i floppy nel 1977. Oggi è su ogni chiavetta USB e scheda di memoria, perché tutti sanno leggerlo. È stato anche il file system radice di butos, prima di ext2. È interessante per il motivo opposto: come offrire file Unix su qualcosa che non ha mai sentito parlare di proprietari, permessi o link.

## Una tabella di frecce

Il disco è diviso in *cluster*. All'inizio c'è una tabella, la File Allocation Table, con un numero per ogni cluster: *qual è il prossimo dello stesso file*. La voce nella cartella dà il primo; da lì si seguono le frecce fino a un valore speciale che significa "fine".

```c [src/fs/fat32/table.c]
    while (idx < index) {
        uint32_t next = fat_get(fs, c);

        if (FAT_IS_EOC(next) || !fat_valid_cluster(fs, next))
            return 0;
        c = next;
        idx++;
    }
```

Una lista concatenata, insomma. Per leggere la fine di un file grande bisogna attraversarlo tutto, anello per anello. Il driver ricorda l'ultimo cluster trovato (`hint_idx`, `hint_clu`), così leggere un file in ordine costa un passo alla volta invece di ricominciare da capo.

Dato che dalla tabella dipende tutto il file system, ce ne sono due copie. Il driver le scrive entrambe.

## Nomi, strato su strato

Una voce di cartella è di 32 byte e ha posto per 8 caratteri di nome e 3 di estensione, maiuscoli. I nomi lunghi sono arrivati nel 1995, e dovevano essere invisibili ai sistemi più vecchi. La soluzione è un trucco famoso: il nome è diviso in pezzi da 13 caratteri, messi in voci finte *prima* di quella vera. Hanno una combinazione di attributi che non aveva senso, quindi il DOS le saltava.

```text
"report 2026.txt"   voce finta, secondo pezzo
"..."               voce finta, primo pezzo
REPORT~1.TXT        voce vera: dimensione, data, primo cluster
```

I nomi sono in UTF-16, mentre i programmi Unix usano UTF-8: il driver converte al confine. E `README` e `readme` sono lo stesso file.

## Quello che non c'è

| Unix vuole | FAT ha | Cosa fa butos |
|---|---|---|
| proprietario, gruppo, permessi | niente | li nasconde nella data di creazione |
| numeri di inode | niente | usa la posizione della voce nella cartella |
| link fisici e simbolici | niente | ritorna `EPERM` |
| file cancellati ma aperti | niente | tiene i cluster fino all'ultima chiusura |

La prima riga merita una spiegazione. Una voce di cartella ha cinque byte per la data di creazione, che POSIX non prevede e che pochi programmi guardano. Nove bit di permessi, tre speciali, utente e gruppo occupano 36 bit. Ci stanno, e resta posto per un segno che dice "questa non è una data". Gli altri sistemi ne vedono semplicemente una strana:

```c [src/fs/fat32/fat32.h]
 *     mode (12 bits) | uid (12 bits) << 12 | gid (12 bits) << 24
```

Quando FAT32 era la radice del sistema, questo ha reso possibili gli utenti e `su`. È un trucco, con i difetti dei trucchi: un altro sistema che riscrive la voce perde i permessi. È uno dei motivi del passaggio a ext2.

## Provalo tu

Se hai un disco con una partizione del genere, root può montarla:

```sh
cat /proc/partitions
mkdir -p /mnt; mount /dev/hda3 /mnt
```

L'immagine fatta da `make` non ne ha. Quella dei test, `qemu/test.img`, sì; `make test` la crea e alla fine la controlla con `fsck.fat`.

## Sorgenti

`src/fs/fat32/fat32.h`, `src/fs/fat32/fat32.c`, `src/fs/fat32/table.c`, `src/fs/fat32/dir.c`
