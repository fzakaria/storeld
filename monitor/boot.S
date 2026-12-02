/*
 * Reset, the trap vector, and the way back to user mode.
 *
 * mscratch points at the save area for the user registers the whole
 * time user mode runs. The save area is an array of 32 doublewords,
 * indexed by register number.
 */
#define REG_BYTES 8
#define SLOT(reg) (reg * REG_BYTES)

    .section .text.boot, "ax"
    .globl _start
_start:
    /* Trap to trap_entry, and run C on the monitor's own stack. */
    la      t0, trap_entry
    csrw    mtvec, t0
    la      sp, __monitor_stack_top

    /* Zero the monitor's uninitialised data. */
    la      t0, __bss_start
    la      t1, __bss_end
1:
    bgeu    t0, t1, 2f
    sd      zero, 0(t0)
    addi    t0, t0, REG_BYTES
    j       1b
2:
    call    monitor_main

    .text
    .balign 4
trap_entry:
    /* Swap t6 with the save area's address, then save every other register. */
    csrrw   t6, mscratch, t6
    sd      x1, SLOT(1)(t6)
    sd      x2, SLOT(2)(t6)
    sd      x3, SLOT(3)(t6)
    sd      x4, SLOT(4)(t6)
    sd      x5, SLOT(5)(t6)
    sd      x6, SLOT(6)(t6)
    sd      x7, SLOT(7)(t6)
    sd      x8, SLOT(8)(t6)
    sd      x9, SLOT(9)(t6)
    sd      x10, SLOT(10)(t6)
    sd      x11, SLOT(11)(t6)
    sd      x12, SLOT(12)(t6)
    sd      x13, SLOT(13)(t6)
    sd      x14, SLOT(14)(t6)
    sd      x15, SLOT(15)(t6)
    sd      x16, SLOT(16)(t6)
    sd      x17, SLOT(17)(t6)
    sd      x18, SLOT(18)(t6)
    sd      x19, SLOT(19)(t6)
    sd      x20, SLOT(20)(t6)
    sd      x21, SLOT(21)(t6)
    sd      x22, SLOT(22)(t6)
    sd      x23, SLOT(23)(t6)
    sd      x24, SLOT(24)(t6)
    sd      x25, SLOT(25)(t6)
    sd      x26, SLOT(26)(t6)
    sd      x27, SLOT(27)(t6)
    sd      x28, SLOT(28)(t6)
    sd      x29, SLOT(29)(t6)
    sd      x30, SLOT(30)(t6)

    /* The user's t6 is in mscratch. Save t6 and put the save area's address back. */
    csrr    t5, mscratch
    sd      t5, SLOT(31)(t6)
    csrw    mscratch, t6

    /* Handle the trap in C, on the monitor's stack. */
    la      sp, __monitor_stack_top
    mv      a0, t6
    call    trap

    .globl resume
resume:
    /* Restore every register from the save area, t6 last, and return to user mode. */
    csrr    t6, mscratch
    ld      x1, SLOT(1)(t6)
    ld      x2, SLOT(2)(t6)
    ld      x3, SLOT(3)(t6)
    ld      x4, SLOT(4)(t6)
    ld      x5, SLOT(5)(t6)
    ld      x6, SLOT(6)(t6)
    ld      x7, SLOT(7)(t6)
    ld      x8, SLOT(8)(t6)
    ld      x9, SLOT(9)(t6)
    ld      x10, SLOT(10)(t6)
    ld      x11, SLOT(11)(t6)
    ld      x12, SLOT(12)(t6)
    ld      x13, SLOT(13)(t6)
    ld      x14, SLOT(14)(t6)
    ld      x15, SLOT(15)(t6)
    ld      x16, SLOT(16)(t6)
    ld      x17, SLOT(17)(t6)
    ld      x18, SLOT(18)(t6)
    ld      x19, SLOT(19)(t6)
    ld      x20, SLOT(20)(t6)
    ld      x21, SLOT(21)(t6)
    ld      x22, SLOT(22)(t6)
    ld      x23, SLOT(23)(t6)
    ld      x24, SLOT(24)(t6)
    ld      x25, SLOT(25)(t6)
    ld      x26, SLOT(26)(t6)
    ld      x27, SLOT(27)(t6)
    ld      x28, SLOT(28)(t6)
    ld      x29, SLOT(29)(t6)
    ld      x30, SLOT(30)(t6)
    ld      x31, SLOT(31)(t6)
    mret
