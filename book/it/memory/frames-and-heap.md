# Pagine fisiche e heap del kernel

Il kernel sa dal BIOS quanta memoria c'è, e dove: in una macchina vera ci sono dei buchi (`src/mm/memmap.c`). Deve ricordarsi quali parti sono occupate. I clienti sono due, con esigenze diverse: l'hardware della paginazione, che vuole pagine intere da 4 KiB, e il codice del kernel stesso, che vuole 40 byte per una struttura. Ci sono quindi due allocatori, il secondo costruito sul primo.

## I frame

La memoria fisica è divisa in *frame* da 4 KiB. Un bit per ciascuno dice se è occupato. Per 768 MiB, il massimo che butos usa, sono 24 KiB di bit.

```c [src/mm/pmm.c]
static uint32_t bitmap[MAX_FRAMES / 32];
/* Users of each allocated frame: page tables of several processes, objects (mm/vmobj.c) */
static uint32_t refs[MAX_FRAMES];
static size_t total_frames;
static size_t free_frames;
/* Lowest frame that may be free */
static size_t hint;
```

`pmm_alloc` cerca un bit a zero, 32 alla volta, partendo dal frame più basso che può essere libero. Ritorna un indirizzo fisico, o 0 quando la memoria è finita: il frame 0 è del BIOS e non viene mai dato a nessuno.

### Contare chi lo usa

L'array accanto alla bitmap è più interessante. Un frame può essere usato in più posti: dopo una `fork`, padre e figlio hanno le stesse pagine; dieci processi che eseguono lo stesso programma ne hanno il codice in memoria una volta sola. Chi può liberare un frame così? Nessuno, da solo. Ogni frame ha quindi un contatore: `pmm_ref` aggiunge un utente, `pmm_free` ne toglie uno, e solo l'ultimo lo libera davvero.

```c [src/mm/pmm.c]
        if (f >= total_frames || !frame_used(f))
            panic("pmm_free: frame 0x%x is not allocated", f * PAGE_SIZE);
        if (--refs[f] > 0)
            continue;
```

Il controllo della prima riga è per i nostri bug. Un frame liberato due volte verrebbe dato a due proprietari, e il danno si vedrebbe molto dopo, da un'altra parte. Meglio fermarsi subito.

## L'heap

`kalloc` e `kfree` sono la `malloc` e la `free` del kernel. L'heap è fatto di blocchi uno dopo l'altro, ognuno con un'intestazione di 16 byte:

```c [src/mm/kheap.c]
struct block {
    uint32_t size;          /* whole block, header included */
    uint32_t magic;
    struct block *next;     /* free blocks only */
    uint32_t pad;
};
```

Quelli liberi sono in una lista ordinata per indirizzo. Per allocare si prende il primo blocco abbastanza grande e lo si taglia. Per liberare si rimette il blocco nella lista e, se tocca quello prima o quello dopo, si fondono: altrimenti la memoria si sbriciolerebbe in pezzi troppo piccoli per servire a qualcosa.

Quando nessun blocco è abbastanza grande, l'heap chiede all'allocatore dei frame almeno 64 frame di fila. Non serve mapparli: grazie alla [mappa diretta](../power-on/higher-half) tutta la memoria ha già un indirizzo nel kernel.

`magic` è un numero noto, uno per i blocchi in uso e uno per quelli liberi. Una `kfree` di un puntatore che non viene da `kalloc`, o già liberato, trova il numero sbagliato e ferma il sistema con un messaggio.

## Scelte

Esistono progetti più veloci. Linux tiene liste di oggetti della stessa dimensione, già pronti, e divide la memoria in potenze di due per trovare in fretta aree grandi. Qui entrambe le ricerche sono lineari. Va bene per due motivi: `hint` rende quasi immediato il caso più comune della bitmap, e il kernel alloca di rado cose grandi.

L'heap può finire, e `kalloc` può ritornare `NULL`. Chi la chiama deve controllare e rispondere `-ENOMEM` al programma: un kernel non può uscire.

## Provalo tu

```sh
cat /proc/meminfo
free
```

Parti da `free`, poi esegui un programma che prende memoria senza usarla, e in seguito la usa:

```sh
cat > eat.c <<'END'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void)
{
    char *p = malloc(100 << 20);
    system("free");
    memset(p, 1, 100 << 20);
    system("free");
    return 0;
}
END
cc -o eat eat.c && ./eat
```

Il primo `free` quasi non si accorge dei 100 MiB. Il motivo è nel [prossimo capitolo](address-spaces).

## Sorgenti

`src/mm/pmm.c`, `src/mm/kheap.c`
