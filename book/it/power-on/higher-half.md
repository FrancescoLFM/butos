# Modalità protetta e kernel in alto

Due passi separano il loader dal kernel. Il primo è uscire dal mondo a 16 bit. Il secondo è più strano: prima che il kernel esegua la sua prima istruzione, gli indirizzi che usa devono smettere di essere quelli dei chip di memoria.

## La modalità protetta

In *modalità protetta* i registri hanno 32 bit, gli indirizzi arrivano a 4 GiB e il processore conosce dei livelli di privilegio, detti ring: 0 per il kernel, 3 per i programmi. Un segmento non è più un numero da moltiplicare per 16, ma un indice in una tabella, la GDT, che dice dove comincia, quanto è lungo e chi può usarlo.

Butos, come quasi tutti i sistemi, rende inutili i segmenti: cominciano tutti da 0 e coprono tutto. La protezione è compito della paginazione. Il passaggio è un bit in un registro di controllo:

```asm [init/init.s]
    # Let's go in 32 bits protected mode
    mov     %cr0, %eax
    or      $0x01, %al
    mov     %eax, %cr0

    ljmp    $0x08, $init_protected
```

Il salto carica il segmento di codice dalla nuova tabella. Da qui in poi i servizi del BIOS non ci sono più, ma tutta la memoria è raggiungibile, e il kernel può essere copiato al suo posto, a 1 MiB:

```asm [init/init.s]
    movl    $(0x80 * SEC), %ecx
    movl    $kernel_start, %esi
    movl    $kernel_relocated_mem, %edi
    rep movsl
```

## La paginazione in un paragrafo

Con la *paginazione* attiva nessun programma vede indirizzi fisici. Il processore taglia in due ogni indirizzo: i 20 bit alti sono il numero di una pagina da 4 KiB, gli altri 12 la posizione al suo interno. Il numero di pagina passa per una tabella tenuta dal kernel, che dà la pagina fisica, o *frame*, dove i dati stanno davvero, e cosa ci si può fare. Ogni processo può avere la propria tabella: lo stesso indirizzo, in due processi, è due cose diverse. Il registro CR3 dice quale tabella è in uso.

Su i386 la tabella ha due livelli. Una *page directory* ha 1024 voci da 4 MiB l'una; una voce punta a una *page table* con 1024 voci da 4 KiB oppure, con il bit chiamato PS, direttamente a 4 MiB di memoria.

## Il kernel va di sopra

Dove deve stare il kernel, in questa nuova mappa? Deve essere mappato in ogni processo, perché un interrupt può arrivare mentre ne gira uno qualsiasi. I programmi vogliono cominciare da indirizzi bassi. Il kernel si prende quindi la cima: da `0xC0000000` in su, l'ultimo GiB. Si chiama *higher half*, metà alta (in realtà è un quarto; il nome è rimasto).

Il kernel è collegato come se si trovasse a `0xC0100000`, mentre sta a `0x00100000`. Lo stage 2, un programma C di una sola funzione, mette d'accordo le due cose:

```c [src/boot/startk.c]
    for (uint32_t i = 0; i < MAPPED_PAGES; i++) {
        uint32_t pde = (i * LARGE_PAGE) | PDE_PRESENT | PDE_WRITE | PDE_LARGE;

        page_directory[i] = pde;
        page_directory[(KERNEL_BASE / LARGE_PAGE) + i] = pde;
    }
```

I primi 16 MiB di memoria compaiono due volte: ai propri indirizzi e a `0xC0000000`. Per un momento servono entrambe le copie. Quando si imposta il bit che attiva la paginazione, l'istruzione successiva viene letta attraverso la tabella, e ha ancora il suo vecchio indirizzo basso. Se esistesse solo la copia alta, quell'istruzione non sarebbe da nessuna parte. Il salto che segue va al kernel, e la copia bassa viene tolta poco dopo.

La mappa del kernel vero e proprio, fatta più tardi da `vmm_init`, conserva l'idea e la estende a tutta la memoria, fino a 768 MiB. Si chiama *mappa diretta* e rende la vita facile: per raggiungere il frame all'indirizzo fisico `p`, il kernel legge a `p + 0xC0000000`.

```c [src/mm/vmm.h]
static force_inline void *phys_to_virt(uintptr_t phys)
{
    return (void *) (phys + KERNEL_BASE);
}
```

Il prezzo è quel limite di 768 MiB. Un kernel a 32 bit che ne vuole di più deve mappare e togliere i frame quando gli servono. Butos preferisce rinunciare al resto della memoria.

## Le prime istruzioni in C

Il punto di ingresso del kernel fa tre cose: azzera le variabili senza valore iniziale (`.bss` non è nel file, e nessun altro la azzera), prepara uno stack e chiama `kmain`.

```asm [src/entry.s]
    mov     $boot_stack_top, %esp
    xor     %ebp, %ebp
    call    kmain
```

Lo zero in EBP segna la fine della catena dei frame dello stack: chi stampa un backtrace sa dove fermarsi.

## Provalo tu

`make debug` avvia QEMU fermo e collega `gdb`, che si ferma a `kmain`. (Quando esci, chiude *tutti* i QEMU in esecuzione sulla tua macchina.) Lì:

```text
(gdb) info registers eip esp cr3
(gdb) x/4i $eip
(gdb) x/4xb 0xc0100000
(gdb) x/4xb 0x00100000
```

Gli ultimi due mostrano gli stessi byte: il kernel, visto attraverso le due mappe dello stage 2.

## Sorgenti

`init/init.s`, `src/boot/startk.c`, `src/entry.s`, `src/butos.ld`, `src/mm/vmm.h`
