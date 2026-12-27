#ifndef DRIVERS_PTY_H
#define DRIVERS_PTY_H

#include <include/def.h>
#include <fs/file.h>

/*
 * Pseudo terminals. Opening /dev/ptmx makes a new pair: the caller gets the
 * master, and /dev/pts/<n> is a terminal (drivers/tty.c) whose keyboard and
 * screen are what is written to and read from the master.
 *
 * The slave can be opened after TIOCSPTLCK has unlocked it. When the last
 * descriptor of the master is closed the terminal is hung up; when nobody
 * has the slave open anymore, reading the master gives what is left and
 * then -EIO.
 */

#define PTY_MAX     64
#define PTY_MAJOR   136

/* devfs open hooks */
int pty_open_master(struct file *f);
int pty_open_slave(int n, struct file *f);
/* Whether /dev/pts/<n> exists */
int pty_exists(int n);
/* Owner and permission bits of /dev/pts/<n>, which exists */
struct vattr *pty_attr(int n);

#endif
