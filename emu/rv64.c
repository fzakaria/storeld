#include "rv64.h"

#define REG_COUNT 32
#define REG_A0 10
#define INSN_SIZE 4
#define XLEN 64

/* Devices of QEMU's virt machine that the monitor uses. */
#define UART_BASE 0x10000000ull
#define UART_SIZE 0x100ull
#define UART_TRANSMIT 0
#define UART_LINE_STATUS 5
/* Line status: the transmitter is idle and its holding register is empty. */
#define UART_LINE_STATUS_IDLE 0x60

#define POWER_BASE 0x00100000ull
#define POWER_SIZE 0x1000ull
#define POWER_PASS 0x5555u
#define POWER_STATUS_MASK 0xffffu
#define POWER_CODE_SHIFT 16

/* Privilege modes, as mstatus.MPP encodes them. */
enum priv { PRIV_USER = 0, PRIV_MACHINE = 3 };

/* Fields of mstatus. */
#define MSTATUS_MIE (1ull << 3)
#define MSTATUS_MPIE (1ull << 7)
#define MSTATUS_MPP_SHIFT 11
#define MSTATUS_MPP_MASK (3ull << MSTATUS_MPP_SHIFT)
#define MSTATUS_WRITABLE (MSTATUS_MIE | MSTATUS_MPIE | MSTATUS_MPP_MASK)

/* Exception causes. */
enum cause {
  CAUSE_FETCH_MISALIGNED = 0,
  CAUSE_FETCH_ACCESS = 1,
  CAUSE_ILLEGAL_INSTRUCTION = 2,
  CAUSE_BREAKPOINT = 3,
  CAUSE_LOAD_ACCESS = 5,
  CAUSE_STORE_ACCESS = 7,
  CAUSE_USER_ECALL = 8,
  CAUSE_MACHINE_ECALL = 11,
};

/* What an access wants, as the bit of a pmpcfg byte that allows it. */
enum access { ACCESS_READ = 0x01, ACCESS_WRITE = 0x02, ACCESS_EXEC = 0x04 };

/* The address-matching field of a pmpcfg byte. */
#define PMP_ENTRIES 16
#define PMP_ENTRIES_PER_CFG 8
#define PMP_CFG_BITS 8
#define PMP_A_SHIFT 3
#define PMP_A_MASK 3
#define PMP_ADDR_SHIFT 2
enum pmp_match { PMP_OFF = 0, PMP_TOR = 1, PMP_NA4 = 2, PMP_NAPOT = 3 };

/* Control and status registers the machine has. */
enum csr {
  CSR_MSTATUS = 0x300,
  CSR_MISA = 0x301,
  CSR_MEDELEG = 0x302,
  CSR_MIDELEG = 0x303,
  CSR_MIE = 0x304,
  CSR_MTVEC = 0x305,
  CSR_MSCRATCH = 0x340,
  CSR_MEPC = 0x341,
  CSR_MCAUSE = 0x342,
  CSR_MTVAL = 0x343,
  CSR_MIP = 0x344,
  CSR_PMPCFG0 = 0x3a0,
  CSR_PMPCFG2 = 0x3a2,
  CSR_PMPADDR0 = 0x3b0,
  CSR_PMPADDR15 = 0x3bf,
  CSR_MHARTID = 0xf14,
};

/* Major opcodes: bits 6..0 of an instruction. */
enum opcode {
  OP_LOAD = 0x03,
  OP_MISC_MEM = 0x0f,
  OP_IMM = 0x13,
  OP_AUIPC = 0x17,
  OP_IMM_32 = 0x1b,
  OP_STORE = 0x23,
  OP_REG = 0x33,
  OP_LUI = 0x37,
  OP_REG_32 = 0x3b,
  OP_BRANCH = 0x63,
  OP_JALR = 0x67,
  OP_JAL = 0x6f,
  OP_SYSTEM = 0x73,
};

/* funct7 values that pick a variant within OP_REG and OP_IMM. */
#define FUNCT7_BASE 0x00
#define FUNCT7_MULDIV 0x01
#define FUNCT7_ALT 0x20

/* The whole encodings of the SYSTEM instructions that take no operands. */
#define INSN_ECALL 0x00000073u
#define INSN_EBREAK 0x00100073u
#define INSN_MRET 0x30200073u
#define INSN_WFI 0x10500073u

struct machine {
  uint64_t x[REG_COUNT];
  uint64_t pc;
  enum priv priv;

  uint64_t mstatus;
  uint64_t mtvec;
  uint64_t mscratch;
  uint64_t mepc;
  uint64_t mcause;
  uint64_t mtval;
  uint8_t pmpcfg[PMP_ENTRIES];
  uint64_t pmpaddr[PMP_ENTRIES];

  /* Set by the power device. */
  int halted;
  uint32_t exit_code;

  /* Set when the instruction being executed trapped or changed privilege. */
  int event_pending;
  enum emu_event event;
};

static struct machine m;
static struct emu_report report;
static uint8_t ram[EMU_RAM_SIZE];

uint8_t *emu_ram(void) { return ram; }

const struct emu_report *emu_last_report(void) { return &report; }

const uint64_t *emu_regs(void) { return m.x; }

void emu_reset(void) {
  struct machine zero = {0};
  struct emu_report no_report = {0};
  m = zero;
  report = no_report;
  m.pc = EMU_RAM_BASE;
  m.priv = PRIV_MACHINE;
}

/* Enter machine mode at mtvec, recording why. */
static void take_trap(enum cause cause, uint64_t tval) {
  /* A trap out of user mode is what the caller of emu_run is watching for. */
  if (m.priv == PRIV_USER) {
    m.event_pending = 1;
    m.event = EMU_TRAP;
    report.cause = cause;
    report.pc = m.pc;
    report.tval = tval;
  }

  m.mepc = m.pc;
  m.mcause = cause;
  m.mtval = tval;

  /* Stack the interrupt enable and the privilege mode in mstatus. */
  uint64_t status = m.mstatus & ~(MSTATUS_MPIE | MSTATUS_MPP_MASK | MSTATUS_MIE);
  if (m.mstatus & MSTATUS_MIE) {
    status |= MSTATUS_MPIE;
  }
  status |= (uint64_t)m.priv << MSTATUS_MPP_SHIFT;
  m.mstatus = status;

  m.priv = PRIV_MACHINE;
  m.pc = m.mtvec & ~3ull;
}

/* The range of addresses PMP entry i matches, as [*base, *end). */
static int pmp_range(int i, uint64_t *base, uint64_t *end) {
  uint64_t addr = m.pmpaddr[i];

  switch ((m.pmpcfg[i] >> PMP_A_SHIFT) & PMP_A_MASK) {
  case PMP_TOR:
    *base = i == 0 ? 0 : m.pmpaddr[i - 1] << PMP_ADDR_SHIFT;
    *end = addr << PMP_ADDR_SHIFT;
    return 1;
  case PMP_NA4:
    *base = addr << PMP_ADDR_SHIFT;
    *end = *base + 4;
    return 1;
  case PMP_NAPOT: {
    /* The number of trailing one bits gives the size: 8 bytes for none, doubling. */
    uint64_t ones = 0;
    while (ones < XLEN && ((addr >> ones) & 1)) {
      ones++;
    }
    uint64_t size = 1ull << (ones + PMP_ADDR_SHIFT + 1);
    *base = (addr & ~((1ull << ones) - 1)) << PMP_ADDR_SHIFT;
    *end = *base + size;
    return 1;
  }
  default:
    return 0;
  }
}

/* Whether the current mode may make this access. Machine mode always may. */
static int pmp_allows(uint64_t addr, uint64_t len, enum access access) {
  if (m.priv == PRIV_MACHINE) {
    return 1;
  }

  /* The lowest-numbered entry that matches any byte of the access decides. */
  for (int i = 0; i < PMP_ENTRIES; i++) {
    uint64_t base, end;
    if (!pmp_range(i, &base, &end)) {
      continue;
    }
    if (addr + len <= base || addr >= end) {
      continue;
    }

    /* An access that straddles the edge of an entry fails. */
    if (addr < base || addr + len > end) {
      return 0;
    }
    return (m.pmpcfg[i] & access) != 0;
  }

  /* User mode gets nothing that no entry grants. */
  return 0;
}

/* A pointer to len bytes of RAM at addr, or null if addr is not RAM. */
static uint8_t *ram_at(uint64_t addr, uint64_t len) {
  if (addr < EMU_RAM_BASE || addr + len > EMU_RAM_BASE + EMU_RAM_SIZE) {
    return 0;
  }
  return &ram[addr - EMU_RAM_BASE];
}

/* Read len bytes, little-endian. Returns 0 if the access faults. */
static int load(uint64_t addr, unsigned len, uint64_t *value) {
  if (!pmp_allows(addr, len, ACCESS_READ)) {
    return 0;
  }

  /* The UART: only the line status register reads as anything. */
  if (addr >= UART_BASE && addr < UART_BASE + UART_SIZE) {
    *value = addr - UART_BASE == UART_LINE_STATUS ? UART_LINE_STATUS_IDLE : 0;
    return 1;
  }

  const uint8_t *bytes = ram_at(addr, len);
  if (bytes == 0) {
    return 0;
  }

  uint64_t result = 0;
  for (unsigned i = 0; i < len; i++) {
    result |= (uint64_t)bytes[i] << (i * 8);
  }
  *value = result;
  return 1;
}

/* Write len bytes, little-endian. Returns 0 if the access faults. */
static int store(uint64_t addr, unsigned len, uint64_t value) {
  if (!pmp_allows(addr, len, ACCESS_WRITE)) {
    return 0;
  }

  /* The UART: a write to the transmit register is a byte of console output. */
  if (addr >= UART_BASE && addr < UART_BASE + UART_SIZE) {
    if (addr - UART_BASE == UART_TRANSMIT) {
      emu_host_putchar((int)(value & 0xff));
    }
    return 1;
  }

  /* The power switch: any write ends the run, and the value says how it went. */
  if (addr >= POWER_BASE && addr < POWER_BASE + POWER_SIZE) {
    m.halted = 1;
    m.exit_code = 0;
    if ((value & POWER_STATUS_MASK) != POWER_PASS) {
      m.exit_code = (uint32_t)(value >> POWER_CODE_SHIFT) | 1u;
    }
    return 1;
  }

  uint8_t *bytes = ram_at(addr, len);
  if (bytes == 0) {
    return 0;
  }
  for (unsigned i = 0; i < len; i++) {
    bytes[i] = (uint8_t)(value >> (i * 8));
  }
  return 1;
}

/* Read a CSR. Returns 0 if the machine has no such CSR. */
static int csr_read(uint32_t csr, uint64_t *value) {
  if (csr >= CSR_PMPADDR0 && csr <= CSR_PMPADDR15) {
    *value = m.pmpaddr[csr - CSR_PMPADDR0];
    return 1;
  }

  switch (csr) {
  case CSR_MSTATUS:
    *value = m.mstatus;
    return 1;
  case CSR_MTVEC:
    *value = m.mtvec;
    return 1;
  case CSR_MSCRATCH:
    *value = m.mscratch;
    return 1;
  case CSR_MEPC:
    *value = m.mepc;
    return 1;
  case CSR_MCAUSE:
    *value = m.mcause;
    return 1;
  case CSR_MTVAL:
    *value = m.mtval;
    return 1;
  case CSR_PMPCFG0:
  case CSR_PMPCFG2: {
    /* pmpcfg0 packs entries 0 to 7 and pmpcfg2 entries 8 to 15, a byte each. */
    int first = csr == CSR_PMPCFG0 ? 0 : PMP_ENTRIES_PER_CFG;
    uint64_t packed = 0;
    for (int i = 0; i < PMP_ENTRIES_PER_CFG; i++) {
      packed |= (uint64_t)m.pmpcfg[first + i] << (i * PMP_CFG_BITS);
    }
    *value = packed;
    return 1;
  }
  /* Registers that exist and read as zero: one hart, no interrupts, no delegation. */
  case CSR_MISA:
  case CSR_MEDELEG:
  case CSR_MIDELEG:
  case CSR_MIE:
  case CSR_MIP:
  case CSR_MHARTID:
    *value = 0;
    return 1;
  default:
    return 0;
  }
}

static void csr_write(uint32_t csr, uint64_t value) {
  if (csr >= CSR_PMPADDR0 && csr <= CSR_PMPADDR15) {
    m.pmpaddr[csr - CSR_PMPADDR0] = value;
    return;
  }

  switch (csr) {
  case CSR_MSTATUS:
    m.mstatus = value & MSTATUS_WRITABLE;
    return;
  case CSR_MTVEC:
    m.mtvec = value;
    return;
  case CSR_MSCRATCH:
    m.mscratch = value;
    return;
  case CSR_MEPC:
    m.mepc = value & ~3ull;
    return;
  case CSR_MCAUSE:
    m.mcause = value;
    return;
  case CSR_MTVAL:
    m.mtval = value;
    return;
  case CSR_PMPCFG0:
  case CSR_PMPCFG2: {
    int first = csr == CSR_PMPCFG0 ? 0 : PMP_ENTRIES_PER_CFG;
    for (int i = 0; i < PMP_ENTRIES_PER_CFG; i++) {
      m.pmpcfg[first + i] = (uint8_t)(value >> (i * PMP_CFG_BITS));
    }
    return;
  }
  default:
    /* The read-as-zero registers ignore writes. */
    return;
  }
}

static int64_t sign_extend(uint64_t value, unsigned bits) {
  return (int64_t)(value << (XLEN - bits)) >> (XLEN - bits);
}

/* The high 64 bits of an unsigned 64 by 64 multiply, from 32-bit halves. */
static uint64_t mulhu(uint64_t a, uint64_t b) {
  uint64_t a_lo = (uint32_t)a, a_hi = a >> 32;
  uint64_t b_lo = (uint32_t)b, b_hi = b >> 32;

  uint64_t lo_lo = a_lo * b_lo;
  uint64_t hi_lo = a_hi * b_lo;
  uint64_t lo_hi = a_lo * b_hi;
  uint64_t hi_hi = a_hi * b_hi;

  uint64_t cross = (lo_lo >> 32) + (uint32_t)hi_lo + (uint32_t)lo_hi;
  return hi_hi + (hi_lo >> 32) + (lo_hi >> 32) + (cross >> 32);
}

static uint64_t mulh(int64_t a, int64_t b) {
  uint64_t high = mulhu((uint64_t)a, (uint64_t)b);
  if (a < 0) {
    high -= (uint64_t)b;
  }
  if (b < 0) {
    high -= (uint64_t)a;
  }
  return high;
}

static uint64_t mulhsu(int64_t a, uint64_t b) {
  uint64_t high = mulhu((uint64_t)a, b);
  if (a < 0) {
    high -= b;
  }
  return high;
}

/* Division as RISC-V defines it: no traps, and fixed answers for the odd cases. */
static uint64_t div_signed(int64_t a, int64_t b) {
  if (b == 0) {
    return ~0ull;
  }
  if (a == INT64_MIN && b == -1) {
    return (uint64_t)a;
  }
  return (uint64_t)(a / b);
}

static uint64_t rem_signed(int64_t a, int64_t b) {
  if (b == 0) {
    return (uint64_t)a;
  }
  if (a == INT64_MIN && b == -1) {
    return 0;
  }
  return (uint64_t)(a % b);
}

static uint64_t div_unsigned(uint64_t a, uint64_t b) { return b == 0 ? ~0ull : a / b; }

static uint64_t rem_unsigned(uint64_t a, uint64_t b) { return b == 0 ? a : a % b; }

/* The M extension's 64-bit operations. */
static uint64_t muldiv(unsigned funct3, uint64_t a, uint64_t b) {
  switch (funct3) {
  case 0:
    return a * b;
  case 1:
    return mulh((int64_t)a, (int64_t)b);
  case 2:
    return mulhsu((int64_t)a, b);
  case 3:
    return mulhu(a, b);
  case 4:
    return div_signed((int64_t)a, (int64_t)b);
  case 5:
    return div_unsigned(a, b);
  case 6:
    return rem_signed((int64_t)a, (int64_t)b);
  default:
    return rem_unsigned(a, b);
  }
}

/* The M extension's 32-bit operations. Returns 0 if funct3 names none. */
static int muldiv_32(unsigned funct3, uint64_t a, uint64_t b, uint64_t *result) {
  int32_t sa = (int32_t)a, sb = (int32_t)b;
  uint32_t ua = (uint32_t)a, ub = (uint32_t)b;

  switch (funct3) {
  case 0:
    *result = (uint64_t)(int64_t)(int32_t)(ua * ub);
    return 1;
  case 4:
    *result = (uint64_t)(int64_t)(int32_t)div_signed(sa, sb);
    return 1;
  case 5:
    *result = (uint64_t)(int64_t)(int32_t)(ub == 0 ? ~0u : ua / ub);
    return 1;
  case 6:
    *result = (uint64_t)(int64_t)(int32_t)rem_signed(sa, sb);
    return 1;
  case 7:
    *result = (uint64_t)(int64_t)(int32_t)(ub == 0 ? ua : ua % ub);
    return 1;
  default:
    return 0;
  }
}

/* The base integer operations shared by OP_REG and OP_IMM. Returns 0 if none matches. */
static int arithmetic(unsigned funct3, unsigned funct7, uint64_t a, uint64_t b, uint64_t *result) {
  unsigned shift = b & (XLEN - 1);

  switch (funct3) {
  case 0:
    *result = funct7 == FUNCT7_ALT ? a - b : a + b;
    return 1;
  case 1:
    *result = a << shift;
    return 1;
  case 2:
    *result = (int64_t)a < (int64_t)b;
    return 1;
  case 3:
    *result = a < b;
    return 1;
  case 4:
    *result = a ^ b;
    return 1;
  case 5:
    *result = funct7 == FUNCT7_ALT ? (uint64_t)((int64_t)a >> shift) : a >> shift;
    return 1;
  case 6:
    *result = a | b;
    return 1;
  default:
    *result = a & b;
    return 1;
  }
}

/* The 32-bit forms: add, subtract and shifts on the low word, sign-extended. */
static int arithmetic_32(unsigned funct3, unsigned funct7, uint64_t a, uint64_t b,
                         uint64_t *result) {
  uint32_t ua = (uint32_t)a;
  unsigned shift = b & 31;

  switch (funct3) {
  case 0:
    *result =
        (uint64_t)(int64_t)(int32_t)(funct7 == FUNCT7_ALT ? ua - (uint32_t)b : ua + (uint32_t)b);
    return 1;
  case 1:
    *result = (uint64_t)(int64_t)(int32_t)(ua << shift);
    return 1;
  case 5:
    if (funct7 == FUNCT7_ALT) {
      *result = (uint64_t)(int64_t)((int32_t)ua >> shift);
      return 1;
    }
    *result = (uint64_t)(int64_t)(int32_t)(ua >> shift);
    return 1;
  default:
    return 0;
  }
}

/* Whether a branch with this funct3 is taken. Returns -1 if funct3 names no branch. */
static int branch_taken(unsigned funct3, uint64_t a, uint64_t b) {
  switch (funct3) {
  case 0:
    return a == b;
  case 1:
    return a != b;
  case 4:
    return (int64_t)a < (int64_t)b;
  case 5:
    return (int64_t)a >= (int64_t)b;
  case 6:
    return a < b;
  case 7:
    return a >= b;
  default:
    return -1;
  }
}

/* Return from machine mode to the mode and pc that the last trap stacked. */
static void do_mret(void) {
  enum priv previous = (enum priv)((m.mstatus & MSTATUS_MPP_MASK) >> MSTATUS_MPP_SHIFT);

  /* Unstack the interrupt enable, and leave user mode as the stacked mode. */
  uint64_t status = m.mstatus & ~(MSTATUS_MIE | MSTATUS_MPP_MASK);
  if (m.mstatus & MSTATUS_MPIE) {
    status |= MSTATUS_MIE;
  }
  m.mstatus = status | MSTATUS_MPIE;

  m.priv = previous;
  m.pc = m.mepc;

  if (previous == PRIV_USER) {
    m.event_pending = 1;
    m.event = EMU_RESUME;
    report.resume_pc = m.pc;
    report.resume_a0 = m.x[REG_A0];
  }
}

/* The SYSTEM opcode: ecall, mret, wfi and the CSR instructions. */
static void do_system(uint32_t insn, unsigned rd, unsigned rs1, unsigned funct3) {
  if (insn == INSN_ECALL) {
    take_trap(m.priv == PRIV_USER ? CAUSE_USER_ECALL : CAUSE_MACHINE_ECALL, 0);
    return;
  }
  if (insn == INSN_EBREAK) {
    take_trap(CAUSE_BREAKPOINT, m.pc);
    return;
  }

  /* Everything else here is privileged. */
  if (m.priv != PRIV_MACHINE) {
    take_trap(CAUSE_ILLEGAL_INSTRUCTION, insn);
    return;
  }
  if (insn == INSN_MRET) {
    do_mret();
    return;
  }
  if (insn == INSN_WFI) {
    m.pc += INSN_SIZE;
    return;
  }

  /* CSR instructions: funct3 1 to 3 take rs1, 5 to 7 take a 5-bit immediate. */
  unsigned operation = funct3 & 3;
  uint32_t csr = insn >> 20;
  uint64_t old;
  if (operation == 0 || !csr_read(csr, &old)) {
    take_trap(CAUSE_ILLEGAL_INSTRUCTION, insn);
    return;
  }

  uint64_t operand = (funct3 & 4) ? rs1 : m.x[rs1];
  if (operation == 1) {
    csr_write(csr, operand);
  } else if (rs1 != 0) {
    csr_write(csr, operation == 2 ? old | operand : old & ~operand);
  }

  if (rd != 0) {
    m.x[rd] = old;
  }
  m.pc += INSN_SIZE;
}

/* Execute the instruction at pc. */
static void step(void) {
  /* Fetch. An instruction is four bytes at a multiple of four. */
  if (m.pc % INSN_SIZE != 0) {
    take_trap(CAUSE_FETCH_MISALIGNED, m.pc);
    return;
  }
  const uint8_t *bytes = ram_at(m.pc, INSN_SIZE);
  if (bytes == 0 || !pmp_allows(m.pc, INSN_SIZE, ACCESS_EXEC)) {
    take_trap(CAUSE_FETCH_ACCESS, m.pc);
    return;
  }
  uint32_t insn = (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16) |
                  ((uint32_t)bytes[3] << 24);
  report.insn = insn;

  /* Decode the fields every format shares. */
  unsigned opcode = insn & 0x7f;
  unsigned rd = (insn >> 7) & 0x1f;
  unsigned funct3 = (insn >> 12) & 7;
  unsigned rs1 = (insn >> 15) & 0x1f;
  unsigned rs2 = (insn >> 20) & 0x1f;
  unsigned funct7 = insn >> 25;
  int64_t imm_i = sign_extend(insn >> 20, 12);
  uint64_t a = m.x[rs1];
  uint64_t b = m.x[rs2];

  uint64_t result = 0;
  uint64_t next_pc = m.pc + INSN_SIZE;

  switch (opcode) {
  case OP_LUI:
    result = (uint64_t)sign_extend(insn & 0xfffff000u, 32);
    break;

  case OP_AUIPC:
    result = m.pc + (uint64_t)sign_extend(insn & 0xfffff000u, 32);
    break;

  case OP_JAL: {
    uint64_t imm = ((insn >> 31) << 20) | (((insn >> 12) & 0xff) << 12) |
                   (((insn >> 20) & 1) << 11) | (((insn >> 21) & 0x3ff) << 1);
    result = next_pc;
    next_pc = m.pc + (uint64_t)sign_extend(imm, 21);
    break;
  }

  case OP_JALR:
    result = next_pc;
    next_pc = (a + (uint64_t)imm_i) & ~1ull;
    break;

  case OP_BRANCH: {
    int taken = branch_taken(funct3, a, b);
    if (taken < 0) {
      take_trap(CAUSE_ILLEGAL_INSTRUCTION, insn);
      return;
    }
    if (taken) {
      uint64_t imm = ((insn >> 31) << 12) | (((insn >> 7) & 1) << 11) |
                     (((insn >> 25) & 0x3f) << 5) | (((insn >> 8) & 0xf) << 1);
      next_pc = m.pc + (uint64_t)sign_extend(imm, 13);
    }
    rd = 0;
    break;
  }

  case OP_LOAD: {
    /* The low two bits of funct3 are the size, and bit 2 means zero-extend. */
    unsigned len = 1u << (funct3 & 3);
    uint64_t addr = a + (uint64_t)imm_i;
    if (funct3 == 7 || !load(addr, len, &result)) {
      take_trap(funct3 == 7 ? CAUSE_ILLEGAL_INSTRUCTION : CAUSE_LOAD_ACCESS,
                funct3 == 7 ? insn : addr);
      return;
    }
    if (!(funct3 & 4)) {
      result = (uint64_t)sign_extend(result, len * 8);
    }
    break;
  }

  case OP_STORE: {
    unsigned len = 1u << (funct3 & 3);
    uint64_t addr = a + (uint64_t)sign_extend(((insn >> 25) << 5) | rd, 12);
    if (funct3 > 3 || !store(addr, len, b)) {
      take_trap(funct3 > 3 ? CAUSE_ILLEGAL_INSTRUCTION : CAUSE_STORE_ACCESS,
                funct3 > 3 ? insn : addr);
      return;
    }
    rd = 0;
    break;
  }

  case OP_IMM: {
    /* Shifts keep a 6-bit amount in the immediate and the variant above it. */
    unsigned variant = (funct3 == 1 || funct3 == 5) ? (funct7 & ~1u) : FUNCT7_BASE;
    arithmetic(funct3, variant, a, (uint64_t)imm_i, &result);
    break;
  }

  case OP_IMM_32: {
    unsigned variant = (funct3 == 1 || funct3 == 5) ? funct7 : FUNCT7_BASE;
    if (!arithmetic_32(funct3, variant, a, (uint64_t)imm_i, &result)) {
      take_trap(CAUSE_ILLEGAL_INSTRUCTION, insn);
      return;
    }
    break;
  }

  case OP_REG:
    if (funct7 == FUNCT7_MULDIV) {
      result = muldiv(funct3, a, b);
      break;
    }
    arithmetic(funct3, funct7, a, b, &result);
    break;

  case OP_REG_32: {
    int known = funct7 == FUNCT7_MULDIV ? muldiv_32(funct3, a, b, &result)
                                        : arithmetic_32(funct3, funct7, a, b, &result);
    if (!known) {
      take_trap(CAUSE_ILLEGAL_INSTRUCTION, insn);
      return;
    }
    break;
  }

  case OP_MISC_MEM:
    /* fence: one hart and no caches, so nothing to order or flush. */
    rd = 0;
    break;

  case OP_SYSTEM:
    do_system(insn, rd, rs1, funct3);
    return;

  default:
    /* Including every Xnix instruction: this core has never heard of them. */
    take_trap(CAUSE_ILLEGAL_INSTRUCTION, insn);
    return;
  }

  if (rd != 0) {
    m.x[rd] = result;
  }
  m.pc = next_pc;
}

enum emu_event emu_run(uint64_t budget) {
  for (uint64_t i = 0; i < budget; i++) {
    if (m.halted) {
      report.exit_code = m.exit_code;
      return EMU_HALT;
    }

    m.event_pending = 0;
    step();
    report.steps++;

    if (m.event_pending) {
      return m.event;
    }
  }

  if (m.halted) {
    report.exit_code = m.exit_code;
    return EMU_HALT;
  }
  return EMU_BUDGET;
}
