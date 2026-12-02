/* The parts of the RISC-V privileged architecture the monitor touches. */
#ifndef MONITOR_RISCV_H
#define MONITOR_RISCV_H

#include <stdint.h>

#define CSR_READ(csr)                                                                              \
  ({                                                                                               \
    unsigned long value_;                                                                          \
    __asm__ volatile("csrr %0, " #csr : "=r"(value_));                                             \
    value_;                                                                                        \
  })

#define CSR_WRITE(csr, value) __asm__ volatile("csrw " #csr ", %0" : : "r"((unsigned long)(value)))

/* mstatus.MPP, the privilege mode that mret returns to. Zero is user mode. */
#define MSTATUS_MPP_MASK (3ul << 11)

/* The values of mcause the monitor tells apart. */
enum trap_cause {
  CAUSE_FETCH_ACCESS = 1,
  CAUSE_ILLEGAL_INSTRUCTION = 2,
  CAUSE_LOAD_ACCESS = 5,
  CAUSE_STORE_ACCESS = 7,
  CAUSE_USER_ECALL = 8,
};

/* Integer registers, by their number in an instruction. */
enum reg {
  REG_ZERO = 0,
  REG_RA = 1,
  REG_SP = 2,
  REG_GP = 3,
  REG_TP = 4,
  REG_T0 = 5,
  REG_T1 = 6,
  REG_T2 = 7,
  REG_S0 = 8,
  REG_S1 = 9,
  REG_A0 = 10,
  REG_A1 = 11,
  REG_A2 = 12,
  REG_A7 = 17,
  REG_S2 = 18,
  REG_S11 = 27,
  REG_T3 = 28,
  REG_T6 = 31,
  REG_COUNT = 32,
};

/* The user registers, saved by trap_entry and restored by resume. */
struct regs {
  uintptr_t x[REG_COUNT];
};

/* A 32-bit instruction has both low bits set; a compressed one does not. */
#define INSN_LENGTH_MASK 3u
#define INSN_LENGTH_32 3u
#define INSN_SIZE 4

#define PAGE_SIZE 4096ul
#define PAGE_ALIGN(value) (((value) + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1))

#endif
