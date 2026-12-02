/*
 * Where things are on QEMU's `virt` machine, which the emulator in
 * emu/ copies.
 *
 * RAM starts at 0x80000000 and the first 16 MiB are used. The monitor
 * is linked at the bottom, the user stack and the store paths follow,
 * and the closure is in memory at CLOSURE_BASE before the first
 * instruction runs: QEMU's loader device puts the closure there.
 */
#ifndef MONITOR_LAYOUT_H
#define MONITOR_LAYOUT_H

/* The 16550 UART's transmit register. */
#define UART_BASE 0x10000000ul

/* The SiFive test device: a write here powers the machine off. */
#define POWER_BASE 0x00100000ul
#define POWER_PASS 0x5555u
#define POWER_FAIL 0x3333u
#define POWER_CODE_SHIFT 16

/* One stack for user mode, shared by every store path on the call chain. */
#define USER_STACK_BASE 0x80100000ul
#define USER_STACK_TOP 0x80110000ul

/* Store paths are copied here, one after another. */
#define STORE_BASE 0x80200000ul
#define STORE_END 0x80800000ul

/* The closure to run, as QEMU's loader device leaves it. */
#define CLOSURE_BASE 0x80800000ul
#define CLOSURE_MAX_SIZE 0x00800000ul

#endif
