#ifndef DRIVERS_E1000_H
#define DRIVERS_E1000_H

/* Intel 8254x gigabit Ethernet (what QEMU emulates as "e1000"): looks for
   cards on the PCI bus and registers an ethN interface for each one */
void e1000_init(void);

#endif
