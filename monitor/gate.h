/*
 * The gate: the semantics of xcall, xtail, xret, xlend, xlendw, xcheck
 * and xcheckw.
 *
 * This prototype reaches the gate through an illegal-instruction trap,
 * because the core it runs on has never heard of Xnix. The functions
 * here are what a core with the extension would do without leaving
 * user mode.
 */
#ifndef MONITOR_GATE_H
#define MONITOR_GATE_H

#include <stdint.h>

#include "pmp.h"
#include "riscv.h"
#include "store.h"

/* Why the running store path was stopped. */
enum fault {
  /* A load, a store or a fetch outside what the store path may touch. */
  FAULT_LOAD,
  FAULT_STORE,
  FAULT_EXEC,
  /* An ecall. System calls are imports of the kernel's store path. */
  FAULT_ECALL,
  /* An instruction no extension defines. */
  FAULT_ILLEGAL,
  /* An xcall whose operand is past the end of the import table. */
  FAULT_IMPORT_RANGE,
  /* An import that lands on neither an xentry nor an xshare. */
  FAULT_NOT_AN_ENTRY,
  /* An xlend of memory the lender cannot itself touch. */
  FAULT_LEND,
  /* More pending lends than a call can carry. */
  FAULT_LEND_COUNT,
  /* Calls nested deeper than the trusted stack. */
  FAULT_CALL_DEPTH,
  /* A system call that does not exist, or with memory the caller cannot touch. */
  FAULT_SYSCALL,
  /* An xcheck of memory the caller did not lend. */
  FAULT_NOT_LENT,
  /* An xcall or xtail made by shared code. */
  FAULT_SHARED_CALL,
  /* An xcall with sp outside the caller's stack window. */
  FAULT_STACK,
};

/* Whether a call returns to the instruction after the call or to ra. */
enum call_return { RETURN_TO_NEXT, RETURN_TO_RA };

/* Start the root store path at its entry, with the whole stack. */
void gate_start(const struct store_path *root, struct regs *regs);

void gate_call(struct regs *regs, uint32_t import_index, enum call_return call_return);
void gate_return(struct regs *regs);
void gate_lend(struct regs *regs, uintptr_t base, uintptr_t len, enum lend_access access);
void gate_check(struct regs *regs, uintptr_t base, uintptr_t len, enum lend_access access);

/* What an access fault at an address turned out to be. */
enum stack_growth { STACK_GREW, STACK_DID_NOT_GROW };

/*
 * The running store path is given its stack a step at a time, so that
 * the gate knows how deep the stack went and can zero that much when
 * the call ends. An access fault below what has been given so far, and
 * inside the stack window, is the stack growing: the access is retried.
 */
enum stack_growth gate_grow_stack(uintptr_t addr);

/*
 * Report a fault of the running store path. The call that entered the
 * store path is unwound and its caller sees XNIX_EFAULT. A fault of
 * the root ends the run.
 */
void gate_fault(struct regs *regs, enum fault fault, uintptr_t addr);

/* Whether the running store path may touch len bytes at addr. */
int gate_can_access(uintptr_t addr, uintptr_t len, enum lend_access access);

const struct store_path *gate_current(void);

#endif
