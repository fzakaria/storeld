/*
 * The system calls of the Xnix monitor. Each one is an export of the
 * kernel's store path, and the "offset" of the export is the system
 * call's number.
 */
#ifndef DEMO_KERNEL_H
#define DEMO_KERNEL_H

/* Write len bytes at text to the console. */
long sys_write(const char *text, unsigned long len);

/* Replace the machine's work with command. On this machine, only say so. */
long sys_exec(const char *command, unsigned long len);

#endif
