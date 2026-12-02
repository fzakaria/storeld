/*
 * The kernel, as store paths see the kernel: a reference like any
 * other, whose imports are system calls.
 *
 * A store path that does not list the kernel among its references has
 * no way to name a system call, and ecall is never legal.
 */
#ifndef MONITOR_KERNEL_H
#define MONITOR_KERNEL_H

#include <stdint.h>

#include "riscv.h"

/*
 * Run system call number for the running store path. Arguments and the
 * result are in a0 and a1. Returns 0 if the call does not exist or
 * names memory the caller cannot touch.
 */
int kernel_syscall(struct regs *regs, uint32_t number);

#endif
