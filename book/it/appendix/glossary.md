# Glossario

**Blocco**: l'unità di un file system, qui 4 KiB. [ext2](../files/ext2)

**Copy-on-write**: condividere una pagina finché qualcuno non ci scrive. [Copy-on-write](../memory/cow-and-mmap)

**Disciplina di linea**: la parte di un terminale che gestisce eco, correzioni e Ctrl+C. [Terminali](../devices/terminals)

**DMA**: un dispositivo legge o scrive la memoria da solo. [Il disco](../files/disk-and-cache)

**Eccezione**: il processore non può completare un'istruzione e chiama il kernel. [Interrupt](../power-on/interrupts)

**ELF**: il formato di programmi e librerie. [Eseguire un programma](../processes/exec)

**File descriptor**: il numero con cui un processo indica un file aperto. [VFS](../files/vfs)

**Frame**: 4 KiB di memoria fisica. [Pagine fisiche](../memory/frames-and-heap)

**Framebuffer**: memoria in cui ogni pixel dello schermo è un numero. [Framebuffer](../devices/framebuffer)

**Futex**: dormire finché una parola di memoria non cambia. [Thread](../processes/threads)

**GDT**: la tabella dei segmenti. [Modalità protetta](../power-on/higher-half)

**GOT**: la tabella con gli indirizzi che il linker dinamico riempie. [Linker dinamico](../programs/dynamic-linker)

**IDT**: la tabella che associa una funzione a ogni interrupt. [Interrupt](../power-on/interrupts)

**Inode**: un file sul disco, senza il suo nome. [ext2](../files/ext2)

**Interrupt**: un dispositivo chiede l'attenzione del processore. [Interrupt](../power-on/interrupts)

**Mappa diretta**: la parte degli indirizzi del kernel che corrisponde uno a uno alla memoria fisica. [Kernel in alto](../power-on/higher-half)

**MBR**: il primo settore del disco. [Settore di avvio](../power-on/boot-sector)

**Page fault**: accesso a una pagina che non c'è o che non lo permette. [Spazi di indirizzi](../memory/address-spaces)

**Pagina**: 4 KiB di indirizzi virtuali. [Modalità protetta](../power-on/higher-half)

**PIC**: il chip che raccoglie gli interrupt dei dispositivi. [Interrupt](../power-on/interrupts)

**Prelazione**: togliere il processore a chi lo sta usando. [Scheduler](../processes/scheduler)

**Pseudo terminale**: un terminale con un programma all'altro capo. [Terminali](../devices/terminals)

**Rilocazione**: correggere un indirizzo quando si conosce. [Linker dinamico](../programs/dynamic-linker)

**Ring**: livello di privilegio del processore: 0 è il kernel, 3 i programmi. [Modalità protetta](../power-on/higher-half)

**Segnale**: un avviso che interrompe un processo. [Segnali](../processes/signals)

**Set-user-ID**: un programma che gira con l'identità del suo proprietario. [Utenti](../programs/init-and-users)

**Spazio di indirizzi**: gli indirizzi che un processo può usare, e cosa c'è dietro. [Spazi di indirizzi](../memory/address-spaces)

**System call**: una richiesta di un programma al kernel. [System call](../processes/system-calls)

**Trapframe**: i registri di un programma, salvati quando entra nel kernel. [Interrupt](../power-on/interrupts)

**TSS**: la struttura in cui il processore trova l'indirizzo dello stack del kernel. [Interrupt](../power-on/interrupts)

**VFS**: lo strato che rende uguali tutti i file system. [VFS](../files/vfs)

**VMA**: un intervallo di indirizzi con le stesse proprietà. [Spazi di indirizzi](../memory/address-spaces)

**Vnode**: un file in uso, nella memoria del kernel. [VFS](../files/vfs)

**Zombie**: un processo terminato, a cui il padre non ha ancora chiesto come. [Scheduler](../processes/scheduler)
