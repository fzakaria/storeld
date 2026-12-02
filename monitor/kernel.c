#include "kernel.h"

#include <xnix/image.h>

#include "console.h"
#include "gate.h"

int kernel_syscall(struct regs *regs, uint32_t number) {
  const char *buffer = (const char *)regs->x[REG_A0];
  uintptr_t len = regs->x[REG_A1];

  /* Both calls read a buffer, and the kernel reads on the caller's authority only. */
  if (number >= XNIX_SYS_COUNT) {
    return 0;
  }
  if (!gate_can_access((uintptr_t)buffer, len, LEND_READ)) {
    return 0;
  }

  switch ((enum xnix_syscall)number) {
  case XNIX_SYS_WRITE:
    console_bytes(buffer, len);
    regs->x[REG_A0] = len;
    return 1;

  case XNIX_SYS_EXEC:
    /* There is nothing to run on this machine, so say what would have run. */
    console_str("kernel: exec(\"");
    console_bytes(buffer, len);
    console_str("\") as uid 0\n");
    regs->x[REG_A0] = 0;
    return 1;

  default:
    return 0;
  }
}
