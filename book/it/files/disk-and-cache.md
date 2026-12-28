# Il disco e la sua cache

Un disco è un array di settori da 512 byte, e conosce solo due comandi: leggi questi settori, scrivi questi settori. È anche lento. Un disco meccanico impiega una decina di millisecondi per raggiungere un punto; in quel tempo un processore esegue milioni di istruzioni. Questo capitolo parla di come rivolgersi al disco, e soprattutto di come evitarlo.

## Lasciarlo lavorare da solo

Il primo driver di butos spostava i dati due byte alla volta, con il processore che leggeva di continuo una porta del controller (*PIO*, programmed I/O). In un emulatore ognuna di quelle letture significa uscire dalla macchina virtuale. Era insopportabilmente lento.

Con il *DMA* (direct memory access) è il controller a scrivere in memoria. Il driver prepara una tabella che dice dove vanno i dati, e dà il comando:

```c [src/drivers/ata.c]
    while (left > 0) {
        uint32_t len = MIN(left, 0x10000 - (addr & 0xFFFF));

        table[n].addr = addr;
        table[n].len = (uint16_t) len;
        table[n].flags = 0;
        addr += len;
        left -= len;
        n++;
    }
```

Gli indirizzi sono *fisici*: il controller non sa niente di page table. Lo strano calcolo di `len` c'è perché un pezzo non può attraversare un confine di 64 KiB, eredità degli anni '80. Il PIO è rimasto come piano B per quando il DMA fallisce.

Una cosa sorprenderebbe chi conosce altri kernel: dato il comando, butos aspetta la fine in un ciclo, senza mettere a dormire il thread. In cambio, *i file system non dormono mai*. Dato che il kernel [non è prelazionabile](../power-on/interrupts), un'operazione su un file system va dall'inizio alla fine senza nessuno in mezzo, e non ha bisogno di lock. È una delle semplificazioni più importanti di butos. Su un vero disco lento, tutto il sistema si fermerebbe a ogni lettura.

## I dispositivi a blocchi

Sopra il driver c'è uno strato sottile, `src/fs/blk.c`, che dà un nome a ogni disco e a ogni partizione: `hda` è il disco intero, `hda2` la sua seconda partizione; i dischi USB sono `sda`, `sdb` e così via, e vanno e vengono. Una partizione è solo un intervallo: a ogni richiesta si somma il numero del suo primo settore. I file system vedono un array che parte da 0.

## La cache

I programmi leggono più e più volte le stesse cose: `/bin`, `/etc/passwd`, la cartella in cui ti trovi. I blocchi letti restano quindi in memoria, finché c'è posto.

```c [src/fs/bcache.h]
struct buf {
    uint32_t lba;
    int refcount;
    int valid;
    int dirty;
    uint8_t *data;
    struct buf *hash_next;
    struct buf *lru_prev, *lru_next;
};
```

Ogni buffer sta in due strutture insieme. Una tabella hash lo trova dal numero di blocco. Una lista li tiene in ordine di uso: quando serve posto, se ne va quello inutilizzato da più tempo (*LRU*, least recently used). Mentre qualcuno usa un buffer, il suo contatore impedisce che venga riciclato.

La cache del file system radice prende un sedicesimo della memoria: 48 MiB dei 768 in uso.

### Prima che lo chiedano

Chi legge il blocco 10 di un file con ogni probabilità vorrà l'11 e il 12. Se sul disco sono vicini, il file system li chiede tutti con una sola richiesta (*read-ahead*). Una richiesta di 64 KiB costa poco più di una di 4.

### Scrivere più tardi

Una scrittura cambia solo il buffer in memoria e lo segna come *dirty*. Il disco si aggiorna dopo, tutto insieme. Se un programma scrive un file un byte alla volta, il disco vede una scrittura sola. Quando è il momento, i blocchi modificati vengono ordinati per posizione, e quelli consecutivi partono insieme:

```c [src/fs/bcache.c]
        while (i + run < n && run < c->run_max && list[i + run]->lba == list[i]->lba + run)
            run++;
```

Il prezzo: se manca la corrente, ciò che è solo in memoria va perso. Butos è prudente. La cache viene scritta quando si chiude un file modificato, e a ogni operazione che cambia una cartella. Un sistema come Linux aspetta anche trenta secondi, e si protegge con un journal.

## Provalo tu

```sh
grep KernelHeap /proc/meminfo
time cat /usr/bin/* > /dev/null     # dal disco
time cat /usr/bin/* > /dev/null     # dalla memoria
```

La seconda volta è più veloce, ma di poco: il "disco" è un file del tuo computer, che lo tiene in una cache sua. Su un disco vero la differenza è grande. `KernelHeap` è in gran parte la cache del disco.

## Sorgenti

`src/drivers/ata.c`, `src/fs/blk.c`, `src/fs/bcache.c`
