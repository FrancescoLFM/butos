---
layout: home
title: butos
titleTemplate: Come funziona un piccolo sistema operativo

hero:
  name: butos
  text: Un sistema operativo che si può leggere
  tagline: Dal primo settore del disco a un desktop con un browser. Questo libro segue tutta la strada, un meccanismo alla volta, sul codice che lo realizza.
  image:
    src: /mascot.png
    alt: La mascotte di butos, una renna con la sciarpa rossa
  actions:
    - theme: brand
      text: Leggi il libro
      link: /it/prologue/what-is-butos
    - theme: alt
      text: Compilalo e avvialo
      link: /it/prologue/build-and-run
    - theme: alt
      text: Codice sorgente
      link: https://github.com/FrancescoLFM/butos

features:
  - title: Kernel
    details: Memoria virtuale con copy-on-write, thread con prelazione, segnali, ext2 e FAT32, TCP/IP, USB. Circa 35.000 righe di C e assembly.
    link: /it/power-on/interrupts
    linkText: Si parte da kmain
  - title: Programmi
    details: Una libreria C scritta da zero, un linker dinamico, una shell POSIX, più di cento comandi e un compilatore C che sa compilare se stesso.
    link: /it/programs/libc
    linkText: Sopra il kernel
  - title: Desktop
    details: Server X, GTK 2 e Xfce 4.12, compilati dai sorgenti originali con piccole patch.
    link: /it/desktop/ports
    linkText: Il software degli altri
---
