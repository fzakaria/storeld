#include "gate.h"

#include <xnix/encoding.h>
#include <xnix/image.h>

#include "console.h"
#include "kernel.h"
#include "layout.h"

#define TRUSTED_STACK_DEPTH 16

/* Registers the RISC-V calling convention says a callee preserves, besides sp. */
static const uint8_t CALLEE_SAVED[] = {
    REG_GP, REG_TP, REG_S0, REG_S1, 18, 19, 20, 21, 22, 23, 24, 25, 26, REG_S11,
};
#define CALLEE_SAVED_COUNT (sizeof CALLEE_SAVED / sizeof CALLEE_SAVED[0])

/* Registers a callee may leave anything in: the temporaries. */
static const uint8_t TEMPORARIES[] = {REG_T0, REG_T1, REG_T2, REG_T3, 29, 30, REG_T6};
#define TEMPORARIES_COUNT (sizeof TEMPORARIES / sizeof TEMPORARIES[0])

/*
 * One frame of the trusted stack: what xret needs to put the caller
 * back exactly as the caller was. User mode can neither read nor write
 * a frame, so a callee cannot choose where it returns to or what its
 * caller's registers hold afterwards.
 */
struct frame {
  const struct store_path *caller;
  uintptr_t return_pc;
  uintptr_t sp;
  uintptr_t callee_saved[CALLEE_SAVED_COUNT];
  /* Where the caller's own stack window ended. */
  uintptr_t caller_stack_top;
  /* What the caller lent the callee for this call. */
  struct lend lends[PMP_MAX_LENDS];
  unsigned lend_count;
};

static struct frame frames[TRUSTED_STACK_DEPTH];
static unsigned depth;

/* The store path whose code is running, and the top of its stack window. */
static const struct store_path *current;
static uintptr_t stack_top;

/* Lends queued by xlend, waiting for the next xcall. */
static struct lend pending[PMP_MAX_LENDS];
static unsigned pending_count;

const struct store_path *gate_current(void) { return current; }

/* The lends the running store path borrowed from its caller. */
static const struct lend *borrowed(unsigned *count) {
  if (depth == 0) {
    *count = 0;
    return 0;
  }
  *count = frames[depth - 1].lend_count;
  return frames[depth - 1].lends;
}

/* Reprogram memory protection for the running store path. */
static void enter_current(void) {
  unsigned count;
  const struct lend *lends = borrowed(&count);
  pmp_enter(current, stack_top, lends, count);
}

static int within(uintptr_t addr, uintptr_t end, uintptr_t base, uintptr_t limit) {
  return addr >= base && end <= limit;
}

int gate_can_access(uintptr_t addr, uintptr_t len, enum lend_access access) {
  uintptr_t end = addr + len;
  if (end < addr) {
    return 0;
  }

  /* The store path's own constants, for reading only. */
  if (access == LEND_READ && within(addr, end, current->base, store_ro_end(current))) {
    return 1;
  }

  /* The store path's own data, and its window of the stack. */
  if (within(addr, end, store_ro_end(current), store_end(current))) {
    return 1;
  }
  if (within(addr, end, USER_STACK_BASE, stack_top)) {
    return 1;
  }

  /* Memory borrowed from the caller, as far as the caller allowed. */
  unsigned count;
  const struct lend *lends = borrowed(&count);
  for (unsigned i = 0; i < count; i++) {
    if (!within(addr, end, lends[i].base, lends[i].end)) {
      continue;
    }
    if (access == LEND_READ || lends[i].access == LEND_READ_WRITE) {
      return 1;
    }
  }
  return 0;
}

void gate_start(const struct store_path *root, struct regs *regs) {
  current = root;
  stack_top = USER_STACK_TOP;
  depth = 0;
  pending_count = 0;

  regs->x[REG_SP] = USER_STACK_TOP;
  CSR_WRITE(mepc, root->base + root->header->entry);
  enter_current();
}

void gate_lend(struct regs *regs, uintptr_t base, uintptr_t len, enum lend_access access) {
  uintptr_t pc = CSR_READ(mepc);

  if (pending_count == PMP_MAX_LENDS) {
    gate_fault(regs, FAULT_LEND_COUNT, base);
    return;
  }

  /* A store path can lend only what the store path itself can touch. */
  if (!gate_can_access(base, len, access)) {
    gate_fault(regs, FAULT_LEND, base);
    return;
  }

  pending[pending_count].base = base;
  pending[pending_count].end = base + len;
  pending[pending_count].access = access;
  pending_count++;

  CSR_WRITE(mepc, pc + INSN_SIZE);
}

/* Whether the 32-bit instruction at addr is an xentry. */
static int is_entry(uintptr_t addr) {
  const uint8_t *bytes = (const uint8_t *)addr;
  uint32_t insn = (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16) |
                  ((uint32_t)bytes[3] << 24);
  return insn == XNIX_MATCH_XENTRY;
}

void gate_call(struct regs *regs, uint32_t import_index, enum call_return call_return) {
  uintptr_t pc = CSR_READ(mepc);
  uintptr_t return_pc = pc + INSN_SIZE;
  if (call_return == RETURN_TO_RA) {
    return_pc = regs->x[REG_RA];
  }

  /* The operand names an import of the running store path, and nothing else. */
  if (import_index >= current->header->nimports) {
    gate_fault(regs, FAULT_IMPORT_RANGE, import_index);
    return;
  }
  const struct xnix_import *import = &store_imports(current)[import_index];
  const struct store_path *callee = current->refs[import->slot];

  /* An import of the kernel is a system call. The kernel borrows nothing. */
  if (callee->header->kind == XNIX_KIND_KERNEL) {
    pending_count = 0;
    if (!kernel_syscall(regs, import->offset)) {
      gate_fault(regs, FAULT_SYSCALL, import->offset);
      return;
    }
    CSR_WRITE(mepc, return_pc);
    return;
  }

  /* The offset has to be one the callee chose to export. */
  uintptr_t target = callee->base + import->offset;
  if (import->offset + INSN_SIZE > callee->header->ro_size || !is_entry(target)) {
    gate_fault(regs, FAULT_NOT_AN_ENTRY, target);
    return;
  }
  if (depth == TRUSTED_STACK_DEPTH) {
    gate_fault(regs, FAULT_CALL_DEPTH, target);
    return;
  }

  /* Remember everything the caller needs back. */
  struct frame *frame = &frames[depth++];
  frame->caller = current;
  frame->return_pc = return_pc;
  frame->sp = regs->x[REG_SP];
  frame->caller_stack_top = stack_top;
  for (unsigned i = 0; i < CALLEE_SAVED_COUNT; i++) {
    frame->callee_saved[i] = regs->x[CALLEE_SAVED[i]];
  }

  /* The pending lends become the callee's borrows. */
  frame->lend_count = pending_count;
  for (unsigned i = 0; i < pending_count; i++) {
    frame->lends[i] = pending[i];
  }
  pending_count = 0;

  /* The callee gets the arguments and the stack below the caller, and no leftovers. */
  for (unsigned i = 0; i < TEMPORARIES_COUNT; i++) {
    regs->x[TEMPORARIES[i]] = 0;
  }
  regs->x[REG_RA] = 0;

  current = callee;
  stack_top = frame->sp;
  CSR_WRITE(mepc, target);
  enter_current();
}

/* Pop the top frame and put the caller back. a0 and a1 are left for the result. */
static void pop_frame(struct regs *regs) {
  struct frame *frame = &frames[--depth];

  regs->x[REG_SP] = frame->sp;
  for (unsigned i = 0; i < CALLEE_SAVED_COUNT; i++) {
    regs->x[CALLEE_SAVED[i]] = frame->callee_saved[i];
  }

  /* Nothing of the callee's survives except the result. */
  for (unsigned i = 0; i < TEMPORARIES_COUNT; i++) {
    regs->x[TEMPORARIES[i]] = 0;
  }
  for (unsigned reg = REG_A2; reg <= REG_A7; reg++) {
    regs->x[reg] = 0;
  }
  regs->x[REG_RA] = 0;

  /* Lends the callee queued and never used die with the call. */
  pending_count = 0;

  current = frame->caller;
  stack_top = frame->caller_stack_top;
  CSR_WRITE(mepc, frame->return_pc);
  enter_current();
}

void gate_return(struct regs *regs) {
  /* The root has nobody to return to: its result is the machine's. */
  if (depth == 0) {
    console_str("xnix: root returned ");
    console_dec(regs->x[REG_A0]);
    console_char('\n');
    console_poweroff(regs->x[REG_A0] == 0 ? POWER_OK : POWER_ERROR);
  }

  pop_frame(regs);
}

/* Say who owns addr, for a report. */
static void print_owner(uintptr_t addr) {
  const struct store_path *owner = store_owner(addr);
  if (owner != 0) {
    console_str(store_name(owner));
    return;
  }
  if (addr >= USER_STACK_BASE && addr < USER_STACK_TOP) {
    console_str("the stack frames of its callers");
    return;
  }
  if (addr < STORE_BASE) {
    console_str("the monitor");
    return;
  }
  console_str("nobody");
}

static void print_field(const char *label, const char *value) {
  console_str("      ");
  console_str(label);
  console_str(value);
  console_char('\n');
}

/* Whether the running store path has the kernel among its references. */
static int references_kernel(void) {
  for (uint32_t slot = 0; slot < current->header->nrefs; slot++) {
    if (current->refs[slot]->header->kind == XNIX_KIND_KERNEL) {
      return 1;
    }
  }
  return 0;
}

/* The first line of a report: what was attempted. */
static void print_attempt(enum fault fault, uintptr_t addr) {
  console_str("xnix: DENIED ");
  switch (fault) {
  case FAULT_LOAD:
    console_str("load from ");
    console_addr(addr);
    break;
  case FAULT_STORE:
    console_str("store to ");
    console_addr(addr);
    break;
  case FAULT_EXEC:
    console_str("exec at ");
    console_addr(addr);
    break;
  case FAULT_ECALL:
    console_str("ecall");
    break;
  case FAULT_ILLEGAL:
    console_str("illegal instruction at ");
    console_addr(addr);
    break;
  case FAULT_IMPORT_RANGE:
    console_str("xcall ");
    console_dec(addr);
    break;
  case FAULT_NOT_AN_ENTRY:
    console_str("xcall to ");
    console_addr(addr);
    console_str(", which is not an xentry");
    break;
  case FAULT_LEND:
    console_str("xlend of ");
    console_addr(addr);
    break;
  case FAULT_LEND_COUNT:
    console_str("xlend: too many lends for one call");
    break;
  case FAULT_CALL_DEPTH:
    console_str("xcall: the trusted stack is full");
    break;
  case FAULT_SYSCALL:
    console_str("system call ");
    console_dec(addr);
    break;
  }
  console_char('\n');
}

/* The lines of a report that explain the rule the attempt broke. */
static void print_reason(enum fault fault, uintptr_t addr) {
  switch (fault) {
  case FAULT_LOAD:
  case FAULT_STORE:
  case FAULT_EXEC:
  case FAULT_LEND:
    console_str("      owner ");
    print_owner(addr);
    console_char('\n');
    break;
  case FAULT_ECALL:
    if (references_kernel()) {
      print_field("why   ", "a system call is an xcall on an import of the kernel");
      break;
    }
    print_field("why   ", "the kernel is not among its references");
    break;
  case FAULT_IMPORT_RANGE:
    console_str("      why   its import table has ");
    console_dec(current->header->nimports);
    console_str(" entries\n");
    break;
  default:
    break;
  }
}

void gate_fault(struct regs *regs, enum fault fault, uintptr_t addr) {
  print_attempt(fault, addr);
  print_field("by    ", store_name(current));
  print_reason(fault, addr);

  /* A fault in the root has no caller to report to. */
  if (depth == 0) {
    print_field("then  ", "the root store path was stopped");
    console_poweroff(POWER_ERROR);
  }

  /* Unwind the call. The caller sees an error where the result would be. */
  pop_frame(regs);
  regs->x[REG_A0] = (uintptr_t)XNIX_EFAULT;
  regs->x[REG_A1] = (uintptr_t)fault;
  print_field("then  call unwound, error returned to ", store_name(current));
}
