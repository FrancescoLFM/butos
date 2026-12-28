# Dal BIOS al settore di avvio

Quando si accende un PC, il processore si comporta come uno del 1978: registri a 16 bit, indirizzi di 20 bit, nessuna protezione. Il BIOS, un programma nella ROM della scheda, controlla l'hardware, cerca un disco da cui partire, ne legge **un settore** all'indirizzo `0x7C00` e ci salta. Un settore sono 512 byte, e gli ultimi due devono essere `0x55 0xAA`. Tutto il resto spetta a quei 512 byte.

Un kernel di 270 KiB non ci sta. L'avvio è quindi una staffetta: ogni programma è grande appena quanto basta per caricare il successivo.

<Diagram name="disk" />

## Il primo settore

Il primo settore di un disco partizionato è il *Master Boot Record*. Contiene un po' di codice e, in una posizione fissa verso la fine, la tabella delle partizioni. Per convenzione carica il settore di avvio di una partizione allo stesso indirizzo in cui si trova lui, `0x7C00`. La prima cosa da fare è quindi togliersi di mezzo:

```asm [init/mbr/mbr.s]
copy_loop:
    movw    $0x0100, %cx
    movw    $0x7c00, %si
    movw    $0x0600, %di
    rep movsw
    
    ljmp $0, $read_PT1
```

256 parole da `0x7C00` a `0x0600`, poi un salto dentro la copia. Da lì chiede al BIOS il settore 1 con `int $0x13`. In questa modalità il BIOS è l'unico driver che esiste: il programma mette nei registri il numero di una funzione e i suoi argomenti, e solleva un interrupt software.

## Il loader

Il settore 1 ha più da fare. Legge due cose: lo *stage 2*, un piccolo programma in C, e il kernel.

```asm [init/init.s]
    # Reading the kernel bootloader from the disk
    movb    %dl, (drive_number)
    mov     $bootloader_lba, %cx
    mov     $bootloader_size, %ax
    mov     $bootloader_start, %bx
    call    read_sector
    # Reading the kernel from the disk
    mov     $kernel_lba, %cx
    mov     (num_sectors), %ax
    mov     $kernel_start, %bx
    call    read_sector
```

Dove si trovano sul disco? I numeri vengono dalla compilazione. `layout.mk` misura i file appena prodotti e passa le posizioni all'assembler come simboli, quindi non c'è nessuna tabella da aggiornare a mano: un kernel più grande sposta quello che viene dopo.

```make [layout.mk]
STAGE2_LBA      = 2
STAGE2_SECTORS  = $(call sectors_of,$(STAGE2_BIN))
KERNEL_LBA      = $(shell echo $$(( $(STAGE2_LBA) + $(STAGE2_SECTORS) )))
KERNEL_SECTORS  = $(call sectors_of,$(KERNEL_BIN))
ROOT_LBA        = $(shell echo $$(( $(KERNEL_LBA) + $(KERNEL_SECTORS) )))
```

È anche il motivo per cui la partizione radice non sta a una posizione tonda.

Prima di andarsene, il loader chiede al BIOS altre due cose che solo il BIOS può dare: la *mappa della memoria*, cioè l'elenco di quali indirizzi sono RAM e quali sono occupati, e la *linea A20*. La seconda è una vecchia storia: per restare compatibili con i programmi del 1981, i PC possono partire con il bit 20 di ogni indirizzo bloccato a zero, così che il secondo megabyte sembri il primo. Un kernel copiato a 1 MiB finirebbe sopra la tabella degli interrupt.

## Il limite dei 20 bit

In questa modalità un indirizzo è fatto di due numeri a 16 bit, un *segmento* e un *offset*: `segmento × 16 + offset`. Il massimo raggiungibile è circa 1 MiB, e i 384 KiB più in alto sono della memoria video e del BIOS. Il kernel vuole stare a 1 MiB, dove comincia la memoria libera, ma il BIOS lì non può scrivere.

Il kernel viene quindi caricato in basso, da `0xF000` fino al massimo a `0x9FC00`, e spostato in seguito. Quella finestra è di 1158 settori, 579 KiB: se un giorno il kernel non ci stesse, il makefile si ferma. Inoltre una singola lettura non deve attraversare un segmento di 64 KiB, quindi `read_sector` divide il lavoro in pezzi.

Questo limite è una scelta. Loader come GRUB vanno avanti e indietro tra le due modalità e copiano un pezzo alla volta. Butos oggi usa metà della finestra, e la strada più semplice basta.

## Provalo tu

La tabella delle partizioni è al byte 446 del disco: due voci da 16 byte. Dentro butos, come root:

```sh
od -A d -t x1 -j 446 -N 32 /dev/hda
cat /proc/partitions
```

In ogni riga il quinto byte è il tipo (`83` è un file system Linux) e gli ultimi otto sono il primo settore e la lunghezza, a partire dal byte meno significativo. Confronta la seconda riga con `hda2`. Se sei partito da una chiavetta USB, il disco è `sda`.

## Sorgenti

`init/mbr/mbr.s`, `init/init.s`, `init/include/macro.s`, `layout.mk`
