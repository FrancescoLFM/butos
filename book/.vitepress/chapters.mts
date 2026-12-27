// The book: parts and chapters in reading order. A chapter is <part>/<file>.md, and the
// Italian one it/<part>/<file>.md: scripts/check_book.py wants both.
export interface Chapter { file: string; en: string; it: string }
export interface Part { dir: string; en: string; it: string; chapters: Chapter[] }

export const parts: Part[] = [
  { dir: 'prologue', en: 'Prologue', it: 'Prologo', chapters: [
    { file: 'what-is-butos', en: 'What butos is', it: "Cos'è butos" },
    { file: 'build-and-run', en: 'Building and running it', it: 'Compilarlo e avviarlo' },
  ] },
  { dir: 'power-on', en: '1. Power on', it: '1. Accensione', chapters: [
    { file: 'boot-sector', en: 'From the BIOS to the boot sector', it: 'Dal BIOS al settore di avvio' },
    { file: 'higher-half', en: 'Protected mode and the higher half', it: 'Modalità protetta e kernel in alto' },
    { file: 'interrupts', en: 'kmain, interrupts and the timer', it: 'kmain, interrupt e timer' },
  ] },
  { dir: 'memory', en: '2. Memory', it: '2. Memoria', chapters: [
    { file: 'frames-and-heap', en: 'Page frames and the kernel heap', it: 'Pagine fisiche e heap del kernel' },
    { file: 'address-spaces', en: 'Address spaces and page faults', it: 'Spazi di indirizzi e page fault' },
    { file: 'cow-and-mmap', en: 'Copy-on-write and mmap', it: 'Copy-on-write e mmap' },
  ] },
  { dir: 'processes', en: '3. Processes', it: '3. Processi', chapters: [
    { file: 'scheduler', en: 'Processes and the scheduler', it: 'Processi e scheduler' },
    { file: 'system-calls', en: 'System calls', it: 'System call' },
    { file: 'exec', en: 'Running a program', it: 'Eseguire un programma' },
    { file: 'signals', en: 'Signals and job control', it: 'Segnali e job control' },
    { file: 'threads', en: 'Threads and futexes', it: 'Thread e futex' },
  ] },
  { dir: 'files', en: '4. Files', it: '4. File', chapters: [
    { file: 'disk-and-cache', en: 'The disk and its cache', it: 'Il disco e la sua cache' },
    { file: 'vfs', en: 'The virtual file system', it: 'Il file system virtuale' },
    { file: 'ext2', en: 'ext2, the root', it: 'ext2, la radice' },
    { file: 'fat32', en: 'FAT32', it: 'FAT32' },
    { file: 'synthetic', en: '/dev, /proc, /tmp and pipes', it: '/dev, /proc, /tmp e pipe' },
  ] },
  { dir: 'devices', en: '5. Devices', it: '5. Dispositivi', chapters: [
    { file: 'terminals', en: 'Terminals and the console', it: 'Terminali e console' },
    { file: 'framebuffer', en: 'The frame buffer', it: 'Il framebuffer' },
    { file: 'input', en: 'Keyboard and mouse', it: 'Tastiera e mouse' },
    { file: 'usb', en: 'USB', it: 'USB' },
  ] },
  { dir: 'network', en: '6. Network', it: '6. Rete', chapters: [
    { file: 'card-to-ip', en: 'From the card to IP', it: 'Dalla scheda a IP' },
    { file: 'tcp', en: 'TCP', it: 'TCP' },
    { file: 'sockets', en: 'Sockets, DNS and TLS', it: 'Socket, DNS e TLS' },
  ] },
  { dir: 'programs', en: '7. Programs', it: '7. Programmi', chapters: [
    { file: 'libc', en: 'The C library', it: 'La libreria C' },
    { file: 'dynamic-linker', en: 'The dynamic linker', it: 'Il linker dinamico' },
    { file: 'shell', en: 'The shell', it: 'La shell' },
    { file: 'init-and-users', en: 'Init, users and permissions', it: 'Init, utenti e permessi' },
    { file: 'self-hosting', en: 'Compiling inside butos', it: 'Compilare dentro butos' },
  ] },
  { dir: 'desktop', en: '8. Desktop', it: '8. Desktop', chapters: [
    { file: 'ports', en: "Other people's software", it: 'Il software degli altri' },
    { file: 'x11', en: 'The X server', it: 'Il server X' },
    { file: 'xfce', en: 'Xfce and its applications', it: 'Xfce e le sue applicazioni' },
  ] },
  { dir: 'appendix', en: 'Appendices', it: 'Appendici', chapters: [
    { file: 'syscalls', en: 'Table of the system calls', it: 'Tabella delle system call' },
    { file: 'debugging', en: 'Debugging and testing', it: 'Debug e test' },
    { file: 'limits', en: 'Known limits', it: 'Limiti noti' },
    { file: 'glossary', en: 'Glossary', it: 'Glossario' },
  ] },
]
