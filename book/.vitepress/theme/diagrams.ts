// The drawings of the book. A text is one string for both languages, or one for each
export type Text = string | { en: string; it: string }
type Tone = 'user' | 'kernel'

interface Flow {
  kind: 'flow'
  caption: Text
  both?: boolean        // arrows in both directions
  rows: { side?: Text; via?: Text; tone?: Tone; boxes: { name: Text; note?: Text }[] }[]
}
interface Ranges {
  kind: 'map'
  caption: Text
  across?: boolean
  ranges: { at?: string; name: Text; note?: Text; size?: number; tone?: Tone }[]
}
interface States {
  kind: 'states'
  caption: Text
  width: number
  height: number
  states: { name: Text; x: number; y: number }[]
  edges: { path: string; label: Text; x: number; y: number; anchor?: 'start' | 'middle' | 'end' }[]
}

const user = { en: 'user mode', it: 'modo utente' }
const kernel = 'kernel'
const hardware = 'hardware'

export const diagrams: Record<string, Flow | Ranges | States> = {
  disk: {
    kind: 'map',
    caption: { en: 'The disk image, in sectors of 512 bytes', it: "L'immagine del disco, in settori da 512 byte" },
    ranges: [
      { at: '0', name: 'MBR', note: { en: 'partition table, loads sector 1', it: 'tabella delle partizioni, carica il settore 1' } },
      { at: '1', name: { en: 'Real-mode loader', it: 'Loader in modalità reale' }, note: { en: 'loads the next two', it: 'carica i due successivi' } },
      { at: 'STAGE2_LBA', name: 'Stage 2', note: { en: 'turns paging on', it: 'attiva la paginazione' } },
      { at: 'KERNEL_LBA', name: 'Kernel', size: 1.3, tone: 'kernel' },
      { at: 'ROOT_LBA', name: { en: 'ext2 partition', it: 'Partizione ext2' }, note: { en: 'the root file system, 512 MiB', it: 'il file system radice, 512 MiB' }, size: 2, tone: 'user' },
    ],
  },
  'address-space': {
    kind: 'map',
    caption: { en: 'The 4 GiB that a process sees, highest address first. Only the lower part differs from one process to the next', it: 'I 4 GiB visti da un processo, dagli indirizzi più alti. Solo la parte bassa cambia da un processo all\'altro' },
    ranges: [
      { at: '0xF0000000', name: { en: 'Device registers and video memory', it: 'Registri dei dispositivi e memoria video' }, tone: 'kernel' },
      { at: '0xC0000000', name: { en: 'Direct map of the RAM', it: 'Mappa diretta della RAM' }, note: { en: 'virtual = physical + 0xC0000000', it: 'virtuale = fisico + 0xC0000000' }, tone: 'kernel', size: 1.4 },
      { at: '0xBF800000', name: 'Stack', note: { en: 'grows down, up to 8 MiB', it: 'cresce verso il basso, fino a 8 MiB' }, tone: 'user' },
      { at: '< 0xB0000000', name: 'mmap', note: { en: 'shared libraries, files, threads; grows down', it: 'librerie condivise, file, thread; cresce verso il basso' }, tone: 'user', size: 1.4 },
      { at: '', name: 'Heap', note: { en: 'brk, right after the program; grows up', it: 'brk, subito dopo il programma; cresce verso l\'alto' }, tone: 'user' },
      { at: '0x08048000', name: { en: 'Program', it: 'Programma' }, note: { en: 'code, constants, variables', it: 'codice, costanti, variabili' }, tone: 'user' },
      { at: '0x00000000', name: { en: 'Never mapped', it: 'Mai mappata' }, note: { en: 'a NULL pointer faults', it: 'un puntatore NULL causa un fault' } },
    ],
  },
  fault: {
    kind: 'flow',
    caption: { en: 'What happens to a page fault', it: 'Cosa succede a un page fault' },
    rows: [
      { boxes: [{ name: { en: 'Page fault', it: 'Page fault' }, note: { en: 'the CPU leaves the address in CR2', it: "la CPU lascia l'indirizzo in CR2" } }] },
      { via: { en: 'is there a region that allows it?', it: "c'è una regione che lo permette?" }, tone: 'kernel', boxes: [
        { name: { en: 'Page missing', it: 'Pagina assente' }, note: { en: 'zeros, or the page of the file', it: 'zeri, o la pagina del file' } },
        { name: { en: 'Write to a shared page', it: 'Scrittura su pagina condivisa' }, note: { en: 'copy it, or take it if nobody else has it', it: 'copiala, o prendila se non ce l\'ha nessun altro' } },
        { name: { en: 'No region', it: 'Nessuna regione' }, note: { en: 'SIGSEGV', it: 'SIGSEGV' } },
      ] },
      { tone: 'user', boxes: [{ name: { en: 'The instruction runs again', it: "L'istruzione riparte" }, note: { en: 'or the handler of the signal, or the process ends', it: 'oppure il gestore del segnale, o il processo termina' } }] },
    ],
  },
  threads: {
    kind: 'states',
    caption: { en: 'The states of a thread', it: 'Gli stati di un thread' },
    width: 640, height: 270,
    states: [
      { name: { en: 'READY', it: 'READY' }, x: 120, y: 60 },
      { name: { en: 'RUNNING', it: 'RUNNING' }, x: 460, y: 60 },
      { name: { en: 'SLEEPING', it: 'SLEEPING' }, x: 290, y: 220 },
      { name: { en: 'DEAD', it: 'DEAD' }, x: 560, y: 220 },
    ],
    edges: [
      { path: 'M182 50 H396', label: 'schedule', x: 290, y: 40 },
      { path: 'M398 72 H184', label: { en: 'end of the slice', it: 'fine del quanto' }, x: 290, y: 92 },
      { path: 'M430 80 330 198', label: 'sleep_on', x: 398, y: 158, anchor: 'start' },
      { path: 'M250 200 150 82', label: { en: 'wake_up, signal, timeout', it: 'wake_up, segnale, timeout' }, x: 182, y: 158, anchor: 'end' },
      { path: 'M485 80 542 198', label: 'exit', x: 526, y: 140, anchor: 'start' },
    ],
  },
  syscall: {
    kind: 'flow',
    caption: { en: 'The way of write() into the kernel and back', it: 'Il percorso di write() nel kernel e ritorno' },
    rows: [
      { side: user, tone: 'user', boxes: [{ name: 'write(1, "hi", 2)', note: { en: 'the libc loads the registers', it: 'la libc carica i registri' } }] },
      { via: 'int $0x80', side: kernel, tone: 'kernel', boxes: [{ name: 'isr_common', note: { en: 'saves the registers as a trapframe', it: 'salva i registri in un trapframe' } }] },
      { tone: 'kernel', boxes: [{ name: 'syscall_dispatch', note: { en: 'EAX is the index in the table', it: "EAX è l'indice nella tabella" } }] },
      { tone: 'kernel', boxes: [{ name: 'sys_write', note: { en: 'checks and copies what it was given', it: 'controlla e copia quello che ha ricevuto' } }] },
      { tone: 'kernel', boxes: [{ name: 'return_to_user', note: { en: 'other threads, signals', it: 'altri thread, segnali' } }] },
      { via: 'iret', side: user, tone: 'user', boxes: [{ name: { en: 'result in EAX', it: 'risultato in EAX' }, note: { en: 'negative: the libc sets errno', it: 'negativo: la libc imposta errno' } }] },
    ],
  },
  files: {
    kind: 'flow', both: true,
    caption: { en: 'From read() to the disk', it: 'Da read() al disco' },
    rows: [
      { side: user, tone: 'user', boxes: [{ name: 'open, read, write, stat...' }] },
      { side: kernel, tone: 'kernel', boxes: [{ name: 'VFS', note: { en: 'paths, vnodes, permissions, mounts', it: 'percorsi, vnode, permessi, mount' } }] },
      { via: 'vnode_ops', tone: 'kernel', boxes: [{ name: 'ext2' }, { name: 'FAT32' }, { name: 'tmpfs' }, { name: 'procfs' }, { name: 'devfs' }] },
      { via: { en: 'the first two', it: 'i primi due' }, tone: 'kernel', boxes: [{ name: { en: 'Block cache', it: 'Cache dei blocchi' }, note: { en: 'LRU, read-ahead, write-back', it: 'LRU, lettura anticipata, scrittura differita' } }] },
      { side: hardware, boxes: [{ name: { en: 'ATA disk', it: 'Disco ATA' }, note: { en: 'DMA, or PIO', it: 'DMA, oppure PIO' } }] },
    ],
  },
  tty: {
    kind: 'flow', both: true,
    caption: { en: 'What lies between a program and who types', it: 'Cosa c\'è tra un programma e chi scrive' },
    rows: [
      { side: user, tone: 'user', boxes: [{ name: 'sh, texted...' }] },
      { via: 'read, write, ioctl', side: kernel, tone: 'kernel', boxes: [{ name: { en: 'Line discipline', it: 'Disciplina di linea' }, note: { en: 'editing, echo, Ctrl+C, job control', it: 'correzione, eco, Ctrl+C, job control' } }] },
      { tone: 'kernel', boxes: [
        { name: { en: 'Console', it: 'Console' }, note: { en: 'keyboard, VT100 emulator', it: 'tastiera, emulatore VT100' } },
        { name: { en: 'Serial port', it: 'Porta seriale' }, note: '/dev/ttyS0' },
        { name: { en: 'Pseudo terminal', it: 'Pseudo terminale' }, note: { en: 'another program: xterm, telnetd', it: 'un altro programma: xterm, telnetd' } },
      ] },
    ],
  },
  input: {
    kind: 'flow',
    caption: { en: 'From a key to who wants it', it: 'Da un tasto a chi lo vuole' },
    rows: [
      { side: hardware, boxes: [{ name: 'PS/2', note: { en: 'scancodes on IRQ 1', it: 'scancode su IRQ 1' } }, { name: 'USB HID', note: { en: 'reports from the device', it: 'report del dispositivo' } }] },
      { side: kernel, tone: 'kernel', boxes: [{ name: 'keyboard_key', note: { en: 'a key code, pressed or released', it: 'un codice di tasto, premuto o rilasciato' } }] },
      { tone: 'kernel', boxes: [
        { name: { en: 'Layout', it: 'Layout' }, note: { en: 'characters for the console', it: 'caratteri per la console' } },
        { name: '/dev/input/event*', note: { en: 'events with their time', it: 'eventi con il loro istante' } },
      ] },
      { side: user, tone: 'user', boxes: [{ name: { en: 'Shell, editor', it: 'Shell, editor' } }, { name: { en: 'X server', it: 'Server X' } }] },
    ],
  },
  usb: {
    kind: 'flow', both: true,
    caption: { en: 'The layers of USB', it: 'Gli strati di USB' },
    rows: [
      { side: kernel, tone: 'kernel', boxes: [{ name: 'hid.c', note: { en: 'keyboards, mice, tablets', it: 'tastiere, mouse, tavolette' } }, { name: 'usb.c', note: { en: 'devices, hubs, the thread that does the work', it: 'dispositivi, hub, il thread che fa il lavoro' } }] },
      { via: 'struct usb_hc_ops', tone: 'kernel', boxes: [{ name: 'uhci.c', note: 'USB 1.1' }, { name: 'ohci.c', note: 'USB 1.1' }, { name: 'ehci.c', note: 'USB 2' }, { name: 'xhci.c', note: 'USB 3' }] },
      { via: 'PCI, DMA', side: hardware, boxes: [{ name: { en: 'Controller', it: 'Controller' } }, { name: 'Hub' }, { name: { en: 'Device', it: 'Dispositivo' } }] },
    ],
  },
  network: {
    kind: 'flow', both: true,
    caption: { en: 'The network, layer by layer', it: 'La rete, strato per strato' },
    rows: [
      { side: user, tone: 'user', boxes: [{ name: 'wget, telnetd, X...' }] },
      { via: 'socket, connect, send, recv', side: kernel, tone: 'kernel', boxes: [{ name: 'socket.c', note: { en: 'a socket is an open file', it: 'un socket è un file aperto' } }] },
      { via: 'struct sock_ops', tone: 'kernel', boxes: [{ name: 'tcp.c' }, { name: 'udp.c' }, { name: 'unix.c', note: { en: 'stays in the kernel', it: 'resta nel kernel' } }] },
      { tone: 'kernel', boxes: [{ name: 'ip.c, icmp.c', note: { en: 'routes, fragments, checksums', it: 'rotte, frammenti, checksum' } }] },
      { tone: 'kernel', boxes: [{ name: 'ether.c', note: 'Ethernet, ARP' }, { name: 'lo', note: { en: 'this machine', it: 'questa macchina' } }] },
      { side: hardware, boxes: [{ name: 'e1000.c', note: { en: 'rings of buffers in memory', it: 'anelli di buffer in memoria' } }] },
    ],
  },
  dynlink: {
    kind: 'flow',
    caption: { en: 'The start of a program that uses shared libraries', it: "L'avvio di un programma che usa librerie condivise" },
    rows: [
      { side: kernel, tone: 'kernel', boxes: [{ name: 'execve', note: { en: 'maps the program and the interpreter it asks for', it: "mappa il programma e l'interprete che chiede" } }] },
      { side: user, tone: 'user', boxes: [{ name: 'libc.so.1', note: { en: 'as the dynamic linker: relocates itself', it: 'come linker dinamico: riloca se stessa' } }] },
      { tone: 'user', boxes: [{ name: { en: 'Libraries', it: 'Librerie' }, note: { en: 'maps the ones that are missing', it: 'mappa quelle che mancano' } }, { name: { en: 'Symbols', it: 'Simboli' }, note: { en: 'writes the addresses where they are needed', it: 'scrive gli indirizzi dove servono' } }] },
      { tone: 'user', boxes: [{ name: 'main', note: { en: 'after the constructors', it: 'dopo i costruttori' } }] },
    ],
  },
  desktop: {
    kind: 'flow', both: true,
    caption: { en: 'Everything under a window', it: 'Tutto quello che c\'è sotto una finestra' },
    rows: [
      { side: user, tone: 'user', boxes: [{ name: 'Thunar, Mousepad, NetSurf...' }, { name: 'xfwm4', note: { en: 'window manager', it: 'gestore delle finestre' } }, { name: 'xfce4-panel' }] },
      { tone: 'user', boxes: [{ name: 'GTK 2, Pango, Cairo' }, { name: 'D-Bus' }] },
      { via: { en: 'Unix socket, shared memory', it: 'socket Unix, memoria condivisa' }, tone: 'user', boxes: [{ name: 'Xfbdev', note: { en: 'the X server', it: 'il server X' } }] },
      { via: 'mmap, read', side: kernel, tone: 'kernel', boxes: [{ name: '/dev/fb0' }, { name: '/dev/input/*' }] },
    ],
  },
}
