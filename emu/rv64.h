/*
 * A small RV64IM machine: machine mode, user mode, PMP, a UART and a
 * power switch. Enough of QEMU's `virt` machine to boot the Xnix
 * monitor, and small enough to compile to WebAssembly and run in a
 * browser tab.
 *
 * The machine knows nothing about Xnix. An Xnix instruction is an
 * illegal instruction here, exactly as on QEMU, and the monitor
 * emulates it.
 */
#ifndef EMU_RV64_H
#define EMU_RV64_H

#include <stdint.h>

/* RAM, as on QEMU's virt machine but only as much as the monitor uses. */
#define EMU_RAM_BASE 0x80000000ull
#define EMU_RAM_SIZE 0x01000000ull

/* Where the closure goes, relative to the start of RAM. See monitor/layout.h. */
#define EMU_CLOSURE_OFFSET 0x00800000ull

/* Why emu_run returned. */
enum emu_event {
  /* The step budget ran out. Call emu_run again. */
  EMU_BUDGET = 0,
  /* User mode trapped into machine mode. */
  EMU_TRAP = 1,
  /* Machine mode returned to user mode. */
  EMU_RESUME = 2,
  /* The machine powered itself off. */
  EMU_HALT = 3,
};

/* What happened, for whoever called emu_run. */
struct emu_report {
  /* For EMU_TRAP: mcause, the trapping pc, mtval and the instruction there. */
  uint64_t cause;
  uint64_t pc;
  uint64_t tval;
  uint32_t insn;
  /* For EMU_HALT: 0 if the machine reported success. */
  uint32_t exit_code;
  /* For EMU_RESUME: the pc user mode resumes at, and the a0 it resumes with. */
  uint64_t resume_pc;
  uint64_t resume_a0;
  /* Instructions executed since reset. */
  uint64_t steps;
};

/* The host prints one byte of console output. */
extern void emu_host_putchar(int c);

/* Put the machine in its reset state. RAM is left as it is. */
void emu_reset(void);

/* The machine's RAM, EMU_RAM_SIZE bytes, to load the monitor and a closure into. */
uint8_t *emu_ram(void);

/* Run for at most budget instructions, or until something worth reporting. */
enum emu_event emu_run(uint64_t budget);

const struct emu_report *emu_last_report(void);

/* The 32 integer registers, to look at between calls of emu_run. */
const uint64_t *emu_regs(void);

#endif
