# Copy-on-write e mmap

In Unix un processo nuovo nasce da `fork`, che duplica quello che la chiama. Molto spesso la prima cosa che fa il figlio è eseguire un altro programma, buttando via la copia. Se `fork` copiasse davvero la memoria, avviare `ls` da una shell copierebbe tutta la shell per niente.

## Copiare dopo, o mai

Dopo una `fork`, padre e figlio hanno gli stessi frame nelle proprie page table, marcati in sola lettura da entrambe le parti:

```c [src/mm/vmm.c]
            if (!(table[j] & (PTE_DEVICE | PTE_SHARED)))
                table[j] &= ~PTE_W;
...
            if (!(table[j] & PTE_DEVICE))
                pmm_ref(table[j] & ~0xFFFu);
```

Finché si limitano a leggere, nessuno se ne accorge. Alla prima scrittura il processore solleva un fault: la pagina c'è, ma non si può scrivere. Il kernel guarda la regione, che dice che scrivere *è* permesso, e capisce: è una pagina condivisa, è ora di copiarla.

```c [src/mm/vmm.c]
    if ((*pte & (PTE_SHARED | PTE_DEVICE | PTE_W)) || pmm_refs(frame) <= 1)
        return 0;
    copy = copy_frame(frame);
    if (copy == 0)
        return -ENOMEM;
    *pte = copy | (*pte & 0xFFF);
    pmm_free(frame);
```

Il conteggio degli utenti del frame mostra la sua utilità nella prima riga. Se l'altro processo non c'è più, o si è già fatto la sua copia, l'utente è uno solo: niente da copiare, la pagina torna semplicemente scrivibile.

Anche il kernel deve rispettare il trucco. Quando `read` scrive in un buffer del programma, quella pagina può essere condivisa pure lei. Si dice al processore (bit WP di CR0) di applicare la sola lettura anche al ring 0, così la copia fatta dal kernel prende lo stesso fault, e la stessa strada.

## File in memoria

`mmap` fa comparire un file nello spazio di indirizzi. Niente `read`, niente buffer: si accede ai byte, e il page fault va a prenderli. Ce ne sono di due tipi:

- `MAP_PRIVATE`: quello che scrivi è tuo. La pagina viene copiata alla prima scrittura, con il meccanismo di prima. Così si caricano programmi e librerie: dieci copie di `sh` in esecuzione ne hanno il codice in memoria una volta sola, mentre ognuna ha le proprie variabili;
- `MAP_SHARED`: quello che scrivi lo vedono tutti quelli che hanno mappato il file, e arriva al file.

Per entrambi serve un posto dove tenere le pagine di un file, uno solo per tutti i processi. È l'*oggetto*:

```c [src/mm/vmobj.h]
struct vmobj {
    struct vnode *vnode;    /* referenced, NULL for anonymous memory */
    struct vma *maps;       /* regions, linked through obj_next */
    uintptr_t *frames;      /* by page number, 0: not there; VMOBJ_DIRTY may be set */
    uint32_t nframes;
    int ntext;              /* regions that are programs running */
};
```

Un file ne ha al massimo uno, finché qualcosa lo mappa. Un fault in una regione con un oggetto gli chiede una pagina; l'oggetto la legge dal file, se non c'è ancora.

Un oggetto senza file è memoria condivisa tra processi, cioè `mmap(MAP_SHARED | MAP_ANONYMOUS)`.

## Chi ha scritto su questa pagina?

Una scrittura su una pagina condivisa non passa dal kernel: è una normale istruzione. Come fa il kernel a sapere che il file va aggiornato? Glielo dice il processore, che imposta un bit, *dirty*, nella voce della page table. `mm_collect_dirty` raccoglie quei bit da tutti i processi che mappano l'oggetto, e le pagine segnate vengono riscritte con `msync`, `fsync`, `sync`, quando qualcuno legge il file, o quando l'ultima regione se ne va.

`read` e `write` sullo stesso file passano da un'altra porta, la cache dei blocchi. Le due devono andare d'accordo, quindi `write` aggiorna anche le pagine dell'oggetto, se c'è, e `read` prima riscrive quelle cambiate. Un sistema con un'unica cache per entrambe le cose, come Linux, questo problema non ce l'ha; ne ha altri.

## Non toccare ciò che sta girando

Se il codice di un programma viene letto dal suo file mentre gira, cosa succede quando qualcuno scrive in quel file? Il programma si troverebbe con un miscuglio di codice vecchio e nuovo. L'oggetto conta quindi le regioni che sono programmi in esecuzione, e aprire in scrittura un file del genere fallisce con `ETXTBSY`, "Text file busy". Per sostituire un programma se ne crea uno nuovo e lo si rinomina sopra il vecchio: chi eseguiva il vecchio continua con quello.

## Provalo tu

```sh
cat > cow.c <<'END'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
int main(void)
{
    size_t n = 100 << 20;
    char *p = malloc(n);
    memset(p, 1, n);
    system("free");
    if (fork() == 0) {
        system("free");         /* the same memory */
        memset(p, 2, n);
        system("free");         /* 100 MiB more */
        _exit(0);
    }
    wait(NULL);
    printf("%d\n", p[0]);       /* still 1 */
    return 0;
}
END
cc -o cow cow.c && ./cow
```

E per il file occupato, come root:

```sh
cp /bin/sleep /tmp/s; /tmp/s 5 & sleep 1; echo x > /tmp/s
```

## Sorgenti

`src/mm/vmm.c`, `src/mm/vmobj.c`, `src/mm/vmobj.h`, `src/sys/sys_mm.c`
