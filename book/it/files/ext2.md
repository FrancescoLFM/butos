# ext2

Un file system trasforma un array di blocchi in un albero di file. ext2, nato con Linux nel 1993, è l'ideale per imparare: ha tutto quello che serve e poco altro, e i suoi discendenti sono ancora la scelta predefinita di molti sistemi Linux.

## Cosa c'è sul disco

La partizione è divisa in blocchi (qui da 4 KiB), raccolti in *gruppi* da 128 MiB. Ogni gruppo ha:

- una **bitmap dei blocchi**, un bit ciascuno: occupato o libero;
- una **bitmap degli inode**;
- la **tabella degli inode**;
- i dati.

All'inizio c'è il *superblocco*, con dimensioni e contatori. I gruppi servono a tenere vicino ciò che si usa insieme: un file ha i blocchi, se possibile, nello stesso gruppo del suo inode, e la testina del disco viaggia meno.

## Gli inode

Un *inode* è un file: proprietario, permessi, date, dimensione, e dove sono i dati. Ha tutto tranne il nome. I nomi sono nelle cartelle, che sono file anche loro, fatti di coppie (nome, numero di inode).

Questa separazione è il motivo per cui un file può avere due nomi (`ln`), per cui rinominare non sposta dati, e per cui `mv` nello stesso file system è istantaneo qualunque sia la dimensione.

```sh
$ ls -i
     13 a.txt
     13 the-same-as-a.txt
```

## Dove sono i blocchi di un file

Un inode ha posto per 15 numeri di blocco. I primi 12 puntano ai dati. Per i file oltre i 48 KiB:

- il 13° punta a un blocco pieno di numeri: altri 1024 blocchi, 4 MiB;
- il 14° a un blocco di blocchi di numeri: 4 GiB;
- il 15° aggiunge un terzo livello.

I file piccoli, cioè quasi tutti, non richiedono altre letture; quelli grandi ne costano una o due in più. `map_path` calcola da che parte andare:

```c [src/fs/ext2/inode.c]
    if (index < EXT2_NDIR) {
        path[0] = index;
        return 0;
    }
    index -= EXT2_NDIR;
    if (index < p) {
        path[0] = EXT2_NDIR;
        path[1] = index;
        return 1;
    }
```

Un puntatore può essere 0: c'è un *buco*. Se scrivi un byte alla posizione un miliardo di un file nuovo si occupano pochi blocchi, e il resto si legge come zeri. L'immagine del disco di butos, sul tuo sistema, è un file di questo tipo.

## Le cartelle

Una cartella è una sequenza di record di lunghezza variabile: numero di inode, lunghezza del record, nome. Per cancellare una voce si allunga quella prima, in modo che la inghiotta. Per trovare un nome si legge tutto in ordine.

È una ricerca lineare: con 100.000 file in una cartella è lenta. ext3 ha aggiunto un indice apposta. Butos non lo usa, ma sa che esiste: quando cambia una cartella toglie il segno che dice che l'indice è valido, così un altro sistema non se ne fiderà.

## Se va via la corrente

Creare un file cambia almeno quattro blocchi: la bitmap, l'inode, la cartella, i contatori. Se la macchina si ferma a metà, non vanno più d'accordo. Per esempio, un blocco segnato come occupato che non è di nessuno.

ext3 ha risolto con un *journal*: prima si scrive ciò che si sta per fare, poi lo si fa. Butos non ce l'ha. Limita i danni scrivendo spesso, e prende da ext3 un'idea sola, la *lista degli orfani*. Un file cancellato mentre era aperto non ha un nome, ma i suoi blocchi sono ancora occupati. Il suo inode è in una lista che parte dal superblocco, e il prossimo mount libera quello che ci trova.

Per rimettere a posto le cose c'è `e2fsck`, da eseguire dall'esterno. È anche il nostro esaminatore: alla fine di `make test` controlla ogni partizione ext2 maltrattata dai test, e non deve avere niente da dire.

## Crearne uno senza montarlo

L'immagine va creata su macOS, che non conosce ext2, e senza essere root. `scripts/mkext2.py` scrive direttamente il file system: superblocco, gruppi, inode, cartelle, a partire da una cartella. Sono circa 400 righe di Python, un buon posto per vedere il formato senza le complicazioni di un driver.

## Provalo tu

```sh
echo hello > a; ln a b; ln -s a c; ls -li a b c; rm a b c
cat > hole.c <<'END'
#include <stdio.h>
int main(void)
{
    FILE *f = fopen("hole", "w");
    fseek(f, 1000000000, SEEK_SET);
    fputc('x', f);
    return fclose(f);
}
END
cc -o makehole hole.c && ./makehole; ls -l hole; du hole; df -h /; rm hole
```

`a` e `b` hanno lo stesso inode. Il file con il buco ha un miliardo di byte e sul disco occupa 12 KiB: un blocco di dati e due di puntatori.

## Sorgenti

`src/fs/ext2/ext2.c`, `src/fs/ext2/inode.c`, `src/fs/ext2/dir.c`, `src/fs/ext2/alloc.c`, `scripts/mkext2.py`, `doc/ext2.md`
