---
layout: home
title: butos
titleTemplate: How a small operating system works

hero:
  name: butos
  text: An operating system you can read
  tagline: From the first sector of the disk to a desktop with a web browser. This book follows the whole way, one mechanism at a time, on the code that does it.
  image:
    src: /mascot.png
    alt: The mascot of butos, a reindeer with a red scarf
  actions:
    - theme: brand
      text: Read the book
      link: /prologue/what-is-butos
    - theme: alt
      text: Build and run it
      link: /prologue/build-and-run
    - theme: alt
      text: Source code
      link: https://github.com/FrancescoLFM/butos

features:
  - title: Kernel
    details: Virtual memory with copy-on-write, preemptive threads, signals, ext2 and FAT32, TCP/IP, USB. About 35,000 lines of C and assembly.
    link: /power-on/interrupts
    linkText: Start from kmain
  - title: Programs
    details: A C library written from scratch, a dynamic linker, a POSIX shell, more than a hundred commands and a C compiler that can compile itself.
    link: /programs/libc
    linkText: Above the kernel
  - title: Desktop
    details: X server, GTK 2 and Xfce 4.12, cross-compiled from their original sources with small patches.
    link: /desktop/ports
    linkText: Other people's software
---
