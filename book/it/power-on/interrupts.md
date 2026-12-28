# kmain, interrupt e timer

`kmain` è l'indice del kernel. Ogni riga fa funzionare qualcosa che serve alle seguenti:

```c [src/main.c]
    gdt_init();
    idt_init();
    serial_init();
    console_init();

    mem = memmap_init();
    vmm_init(mem);
    pmm_init(mem, KERNEL_PHYS_LOAD, virt_to_phys(__kernel_end));
    kheap_init();
    fpu_init();
    video_init();
    proc_init();
```

La console arriva presto, così tutto quello che va storto dopo si può stampare. La memoria viene prima di qualsiasi cosa che ne chieda. Alla fine `kmain` aspetta il disco da cui è partito il computer (uno USB ci mette un secondo o due a farsi vedere), monta il file system radice, avvia il primo programma, `/sbin/init`, e diventa il thread *idle*: quello che gira quando nessun altro vuole girare.

Da lì in poi il kernel non agisce più di sua iniziativa. Reagisce soltanto. Questo capitolo parla di ciò a cui reagisce.

## Tre motivi per fermarsi

Il processore lascia quello che sta facendo ed entra nel kernel per:

- una **eccezione**: l'istruzione non può essere completata. Una divisione per zero, una pagina che non c'è;
- un **interrupt**: un dispositivo chiede attenzione. Un tasto, un pacchetto, il timer;
- una **system call**: è il programma a chiedere, con l'istruzione `int $0x80`.

Funzionano tutti allo stesso modo. Ogni motivo ha un numero da 0 a 255, e una tabella, la IDT, ha per ciascuno l'indirizzo di una funzione. Il processore mette sullo stack il punto in cui era, e salta.

Se era in un programma, su quale stack? Non quello del programma: potrebbe essere ovunque, anche in una zona non mappata. Il processore prende l'indirizzo dello stack del kernel da una struttura chiamata TSS, dove lo scheduler scrive quello del thread che sta per far girare.

## Una porta sola

Piccoli pezzi di codice, uno per numero, portano tutti allo stesso punto:

```asm [src/arch/isr.s]
isr_common:
    pusha
    push    %ds
    push    %es
    push    %fs
    push    %gs
...
    push    %esp
    call    trap_dispatch
    add     $4, %esp
```

Dopo quelle push la cima dello stack è, byte per byte, una struttura C con tutti i registri: `struct trapframe`. Il suo indirizzo è l'argomento della funzione C. Da questo piccolo trucco deriva molto di quello che segue: *un programma che non sta girando è un trapframe su uno stack del kernel*. Per cambiare quello che un programma vedrà quando riprende, si cambia il trapframe. Per creare un processo che ritorna 0 da `fork`, si scrive 0 nel suo `eax`.

`trap_dispatch` guarda il numero e sceglie. La parte interessante è la fine:

```c [src/arch/idt.c]
    /* Rescheduling and signal delivery only happen on the way back to user mode */
    if (user)
        return_to_user(tf);
```

Se l'interrupt è arrivato mentre lavorava il *kernel*, viene gestito e il kernel riprende da dov'era. Nessuno toglie il processore al codice del kernel: è lui a cederlo, quando decide di aspettare. Nel gergo del mestiere, il kernel *non è prelazionabile*. Questo semplifica tutto il resto. Una funzione che non dorme può cambiare dati condivisi senza lock, purché non li tocchino anche i gestori degli interrupt; se li toccano, spegne gli interrupt per un momento, con `irq_save` e `irq_restore`.

## Gli interrupt dei dispositivi

Le linee di interrupt dei dispositivi, 16, passano per un chip (il PIC 8259, due in cascata) che trasforma una linea in un numero. Un driver registra una funzione per la sua linea. I dispositivi PCI devono condividere le linee, quindi può essercene più di una:

```c [src/arch/idt.c]
    for (int i = 0; i < IRQ_SHARED_MAX && irq_handlers[irq][i] != NULL; i++)
        irq_handlers[irq][i](tf);
```

Si chiamano tutti i gestori, e ciascuno chiede al proprio dispositivo se era lui.

## Il battito

Un interrupt non ha niente a che fare con il mondo esterno. Il timer, un chip del primo PC, è impostato per scattare 100 volte al secondo:

```c [src/arch/pit.c]
static void pit_handler(struct trapframe *tf)
{
    ticks++;
    sched_tick(tf);
    timers_run();
}
```

Senza di lui, un programma in un ciclo infinito terrebbe il processore per sempre. Con lui, almeno ogni 10 millisecondi il kernel ha l'occasione di fare altro. `ticks` è anche l'orologio: l'ora si legge una volta sola, all'avvio, da quello alimentato a batteria, e da lì in poi si conta.

Questo fissa la risoluzione di tutto ciò che aspetta. Un programma che chiede di dormire un millisecondo dorme fino al prossimo tick.

## Provalo tu

```sh
dmesg | head                # cosa ha stampato il kernel all'avvio
time sleep 0.001            # un millisecondo diventa un tick o due
```

Per vedere un'eccezione arrivare a un programma, provocane una:

```sh
cat > zero.c <<'END'
int main(void)
{
    volatile int a = 1, b = 0;
    return a / b;
}
END
cc -o zero zero.c && ./zero; echo "status $?"
```

Lo stato è 136: 128 più 8, il numero del segnale `SIGFPE`. Come un'eccezione diventa un segnale è in [Segnali e job control](../processes/signals).

## Sorgenti

`src/main.c`, `src/arch/idt.c`, `src/arch/isr.s`, `src/arch/gdt.c`, `src/arch/pic.c`, `src/arch/pit.c`
