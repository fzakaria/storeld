/*
 * The Xnix monitor: machine-mode firmware that makes a stock RISC-V
 * core behave as if the core had the Xnix extension.
 *
 * At boot the monitor measures and loads a closure. After that the
 * monitor runs only when user mode traps: an Xnix instruction traps
 * as illegal and is emulated, and anything else is a fault of the
 * running store path.
 */
#include <xnix/encoding.h>
#include <xnix/image.h>

#include "console.h"
#include "gate.h"
#include "layout.h"
#include "riscv.h"
#include "store.h"

/* Bytes of a hash printed next to each store path. */
#define HASH_PREFIX 6

/* The kernel's image, linked into the monitor by kernel_image.S. */
extern const uint8_t kernel_image[];
extern const uint8_t kernel_image_end[];

/* The one set of user registers: trap_entry saves here, resume restores from here. */
static struct regs user_regs;

/* Restore the user registers from mscratch's save area and mret. Defined in boot.S. */
__attribute__((noreturn)) void resume(void);

/* Read the 32-bit instruction at pc, which need not be aligned. */
static uint32_t fetch(uintptr_t pc) {
  const uint8_t *bytes = (const uint8_t *)pc;
  return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16) |
         ((uint32_t)bytes[3] << 24);
}

/* Emulate the Xnix instruction at pc, or fault the store path if there is none. */
static void emulate(struct regs *regs, uintptr_t pc) {
  uint32_t insn = fetch(pc);

  /* Every Xnix instruction is 32 bits long. */
  if ((insn & INSN_LENGTH_MASK) != INSN_LENGTH_32) {
    gate_fault(regs, FAULT_ILLEGAL, pc);
    return;
  }

  if ((insn & XNIX_MASK_XCALL) == XNIX_MATCH_XCALL) {
    gate_call(regs, insn >> XNIX_IMPORT_SHIFT, RETURN_TO_NEXT);
    return;
  }
  if ((insn & XNIX_MASK_XTAIL) == XNIX_MATCH_XTAIL) {
    gate_call(regs, insn >> XNIX_IMPORT_SHIFT, RETURN_TO_RA);
    return;
  }
  if ((insn & XNIX_MASK_XRET) == XNIX_MATCH_XRET) {
    gate_return(regs);
    return;
  }

  /* The lends and the checks take the same two registers, so decode them once. */
  uintptr_t base = regs->x[(insn >> XNIX_RS1_SHIFT) & XNIX_REG_MASK];
  uintptr_t len = regs->x[(insn >> XNIX_RS2_SHIFT) & XNIX_REG_MASK];
  if ((insn & XNIX_MASK_XLEND) == XNIX_MATCH_XLEND) {
    gate_lend(regs, base, len, LEND_READ);
    return;
  }
  if ((insn & XNIX_MASK_XLENDW) == XNIX_MATCH_XLENDW) {
    gate_lend(regs, base, len, LEND_READ_WRITE);
    return;
  }
  if ((insn & XNIX_MASK_XCHECK) == XNIX_MATCH_XCHECK) {
    gate_check(regs, base, len, LEND_READ);
    return;
  }
  if ((insn & XNIX_MASK_XCHECKW) == XNIX_MATCH_XCHECKW) {
    gate_check(regs, base, len, LEND_READ_WRITE);
    return;
  }

  gate_fault(regs, FAULT_ILLEGAL, pc);
}

/* Every trap from user mode lands here, with the user registers saved in regs. */
void trap(struct regs *regs) {
  uintptr_t cause = CSR_READ(mcause);
  uintptr_t pc = CSR_READ(mepc);
  uintptr_t addr = CSR_READ(mtval);

  /* A trap out of the monitor itself is a bug in the monitor. */
  if ((CSR_READ(mstatus) & MSTATUS_MPP_MASK) != 0) {
    console_str("xnix: monitor trapped, mcause ");
    console_dec(cause);
    console_str(" at ");
    console_addr(pc);
    console_char('\n');
    console_poweroff(POWER_ERROR);
  }

  switch (cause) {
  case CAUSE_ILLEGAL_INSTRUCTION:
    emulate(regs, pc);
    return;
  case CAUSE_LOAD_ACCESS:
    /* A stack that grew is not a fault: the load runs again. */
    if (gate_grow_stack(addr) == STACK_GREW) {
      return;
    }
    gate_fault(regs, FAULT_LOAD, addr);
    return;
  case CAUSE_STORE_ACCESS:
    /* A stack that grew is not a fault: the store runs again. */
    if (gate_grow_stack(addr) == STACK_GREW) {
      return;
    }
    gate_fault(regs, FAULT_STORE, addr);
    return;
  case CAUSE_FETCH_ACCESS:
    gate_fault(regs, FAULT_EXEC, addr);
    return;
  case CAUSE_USER_ECALL:
    gate_fault(regs, FAULT_ECALL, pc);
    return;
  default:
    gate_fault(regs, FAULT_ILLEGAL, pc);
    return;
  }
}

/* List what was loaded: a measurement, an address and a name per store path. */
static void print_store(void) {
  unsigned loaded = 0;
  for (unsigned i = 0; i < store_count(); i++) {
    if (store_at(i)->header->kind == XNIX_KIND_STORE_PATH) {
      loaded++;
    }
  }

  console_str("xnix: measured ");
  console_dec(loaded);
  console_str(" store paths\n");

  for (unsigned i = 0; i < store_count(); i++) {
    const struct store_path *path = store_at(i);
    if (path->header->kind != XNIX_KIND_STORE_PATH) {
      continue;
    }
    console_str("      ");
    console_hash(path->hash, HASH_PREFIX);
    console_str("  ");
    console_addr(path->base);
    console_str("  ");
    console_str(store_name(path));
    console_char('\n');
  }

  /* The root's hash covers the hash of every reference, and so the whole closure. */
  console_str("xnix: root sha256:");
  console_hash(store_root()->hash, XNIX_HASH_SIZE);
  console_char('\n');
}

__attribute__((noreturn)) void monitor_main(void) {
  /* The kernel is part of the machine, so the kernel's image comes with the monitor. */
  store_add_kernel(kernel_image, (unsigned long)(kernel_image_end - kernel_image));

  if (store_load_closure((const uint8_t *)CLOSURE_BASE) != STORE_OK) {
    console_poweroff(POWER_ERROR);
  }
  print_store();

  /* Hand the machine to the root store path, in user mode. */
  CSR_WRITE(mscratch, &user_regs);
  CSR_WRITE(mstatus, CSR_READ(mstatus) & ~MSTATUS_MPP_MASK);
  gate_start(store_root(), &user_regs);
  resume();
}
