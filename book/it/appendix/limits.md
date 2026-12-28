# Limiti noti

Quello che butos non fa, in un posto solo. Alcune sono scelte, altre lavoro non ancora fatto.

## Macchina

- **Un processore**, 32 bit, avvio da BIOS. Niente UEFI, nessuna versione a 64 bit.
- **768 MiB di memoria** al massimo: quella oltre non si usa.
- Provato in QEMU e, finora, su un solo computer vero, un vecchio ThinkPad. I driver coprono l'hardware che QEMU emula.
- Niente audio, SATA in modalità nativa (AHCI), wireless, né gestione dell'energia oltre allo spegnimento.

## Kernel

- Non è prelazionabile: una system call lunga fa aspettare gli altri.
- Il disco si legge in attesa attiva, senza cedere il processore.
- I tempi di attesa hanno una risoluzione di 10 ms.
- Niente swap. Quando la memoria finisce, i programmi vengono terminati.
- Le pagine di dati si possono eseguire; gli indirizzi non sono casuali.
- Nessun limite alle risorse di un utente.
- Al massimo 256 file aperti per processo.

## File

- ext2 senza journal: dopo un'interruzione di corrente possono restare blocchi persi, da riparare dall'esterno con `e2fsck`.
- File fino a 2 GiB.
- Nelle cartelle si cerca in modo lineare.

## Rete

- Solo IPv4.
- TCP senza window scaling né SACK: lento su connessioni veloci e lontane.
- I certificati revocati dalla loro autorità vengono accettati.
- `telnetd` invia tutto in chiaro. Non c'è SSH.

## Programmi

- Il compilatore interno fa solo programmi statici, quasi senza ottimizzazioni.
- Una sola lingua per i messaggi alla volta, tra l'inglese e quelle incluse quando si compilano i port (l'italiano).
- Le librerie del desktop sono della generazione di GTK 2 e non ricevono più correzioni di sicurezza.

## Sicurezza

Butos è fatto per studiare come funziona un sistema. Ha utenti, permessi, password e controlli, e test che provano ad aggirarli; non ha mai avuto una revisione esterna. Non esporlo su Internet, e non tenerci niente che ti dispiacerebbe perdere.

I documenti tecnici di ogni componente hanno più dettagli: vedi la cartella `doc/` del repository, a partire da `doc/design.md`.
