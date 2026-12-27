# Spazi di indirizzi e page fault

Ogni processo crede di essere solo nella macchina. Il suo programma è a `0x08048000`, il suo stack appena sotto `0xC0000000`, e niente di quello che fa può toccare un altro processo. L'illusione è mantenuta dalle page table: ogni processo ha le proprie, e `CR3` cambia quando il processore passa dall'uno all'altro.

<Diagram name="address-space" />

Il quarto più alto è il kernel, uguale in tutti i processi. Le sue pagine sono marcate in modo che solo il ring 0 possa usarle: un programma che legge lì ottiene un fault.

## Le regioni

Le page table dicono dove si trova ogni pagina *adesso*. Non possono dire cosa *dovrebbe* esserci a un indirizzo dove ancora non c'è niente. Per questo il kernel tiene, per ogni processo, una lista di *regioni* (VMA, virtual memory area):

```c [src/mm/vmm.h]
struct vma {
    uintptr_t start, end;   /* page aligned, end exclusive */
    uint32_t prot;
    enum vma_kind kind;
...
    struct vmobj *obj;      /* what it maps (mm/vmobj.h), NULL: private zeroed memory */
```

Il codice del programma è una regione, leggibile ed eseguibile, che viene da un file. Le variabili sono un'altra, scrivibile. Poi l'heap, lo stack, ogni libreria, ogni `mmap`.

Le regioni sono la promessa; le page table sono quanto è stato consegnato finora.

## Consegna su richiesta

Quando un programma chiede 100 MiB, il kernel aggiunge una regione e ritorna. Non si occupa memoria. Quando il programma tocca una pagina per la prima volta, il processore non trova nulla nella tabella e solleva un *page fault*, l'eccezione 14. Il kernel cerca la regione, prende un frame, lo riempie di zeri, lo mette nella tabella e ritorna. L'istruzione fallita viene eseguita di nuovo, e stavolta funziona. Il programma non lo saprà mai.

<Diagram name="fault" />

La funzione che decide è abbastanza corta da mostrarla quasi tutta:

```c [src/mm/vmm.c]
int vmm_handle_fault(struct mm *mm, uintptr_t addr, uint32_t err)
{
    struct vma *v = mm_find_vma(mm, addr);
    int write = (err & PTE_W) != 0, r;
    uint32_t *pte;

    if (v == NULL || v->prot == PROT_NONE || (write && !(v->prot & PROT_WRITE)))
        return SIGSEGV;
    addr = ALIGN_DOWN(addr, PAGE_SIZE);
    if (!(err & PTE_P)) {
        r = mm_populate_page(mm, addr, v, write);
```

Il processore fornisce un codice di errore: se la pagina c'era, se era una scrittura. Nessuna regione, o una scrittura dove non è permesso scrivere: il risultato è un segnale, `SIGSEGV`, il famoso "Segmentation fault". Altrimenti la pagina viene creata. (Il caso di una pagina che c'è ma non si può scrivere è l'argomento del [prossimo capitolo](cow-and-mmap).)

Questa pigrizia vale molto. Un programma parte senza essere letto tutto dal disco, perché le sue pagine si caricano man mano che vengono eseguite. Uno stack può essere dichiarato di 8 MiB e costare 8 KiB. E perché gli zeri? Perché il frame potrebbe essere stato di un altro processo, con le sue password dentro.

## Quando il kernel tocca la memoria utente

Un programma chiama `read(fd, buf, n)`, e il kernel deve scrivere in `buf`. E se il puntatore è sbagliato? Il kernel non deve cadere perché un programma gli ha passato spazzatura.

Controllare ogni pagina prima della copia sarebbe lento, e comunque sbagliato: con i thread, la risposta potrebbe cambiare nel frattempo. Butos fa come Linux: ci prova e basta. La copia avviene in un solo posto, `src/arch/usercopy.s`, e se da lì arriva un fault che non si può risolvere, il gestore cambia l'indirizzo a cui tornare:

```c [src/arch/idt.c]
    /* A copy_{to,from}_user hit an invalid user address: it returns -EFAULT */
    if (tf->int_no == 14 && addr < USER_END && uaccess_fixup(tf))
        return;

    panic_trap(tf, exception_name(tf->int_no));
```

La funzione di copia ritorna `-EFAULT` come se niente fosse, e così la system call. L'ultima riga è per i fault in qualsiasi altro punto del kernel: quelli sono bug nostri, e il sistema si ferma stampando i registri.

## Limiti

Le page table dell'i386 non hanno un bit che vieti l'esecuzione, quindi `PROT_EXEC` viene registrato ma non fatto rispettare: i dati si possono eseguire. Non c'è swap: quando i frame sono finiti, un page fault che ne chiede uno diventa un `SIGSEGV`.

## Provalo tu

Tre variabili, tre regioni, e gli indirizzi da confrontare con il disegno qui sopra:

```sh
cat > where.c <<'END'
#include <stdio.h>
#include <stdlib.h>
int global;
int main(void)
{
    int local;
    printf("code %p\nglobal %p\n", (void *) main, (void *) &global);
    printf("heap %p\nbig %p\n", malloc(10), malloc(10 << 20));
    printf("stack %p\n", (void *) &local);
    return 0;
}
END
cc -o where where.c && ./where; ./where
```

La seconda esecuzione dà gli stessi numeri: sono indirizzi di due processi diversi. Il blocco grande non viene dall'heap ma da `mmap`. Poi rompi la promessa apposta:

```sh
cat > null.c <<'END'
int main(void) { return *(volatile int *) 0; }
END
cc -o null null.c && ./null; echo "status $?"
```

139 è 128 più 11, `SIGSEGV`.

## Sorgenti

`src/mm/vmm.c`, `src/mm/vmm.h`, `src/arch/uaccess.c`, `src/arch/usercopy.s`, `doc/design.md`
