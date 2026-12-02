#include "pmp.h"

#include "riscv.h"

#define PMP_ENTRIES 16
#define PMP_ENTRIES_PER_CFG 8
#define PMP_CFG_BITS 8

/*
 * pmpaddr holds an address shifted right by two, so a PMP range starts
 * and ends on a multiple of four bytes.
 */
#define PMP_ADDR_SHIFT 2
#define PMP_GRAIN (1ul << PMP_ADDR_SHIFT)

/*
 * The pmpaddr value for the end of a range. An end inside a four-byte
 * grain is rounded up: a lend of seven bytes lets the borrower touch
 * eight. A core that implemented Xnix itself would compare addresses
 * exactly.
 */
static uintptr_t pmp_end(uintptr_t end) { return (end + PMP_GRAIN - 1) >> PMP_ADDR_SHIFT; }

/* Permission and address-matching bits of one pmpcfg byte. */
enum pmp_cfg {
  PMP_OFF = 0x00,
  PMP_R = 0x01,
  PMP_W = 0x02,
  PMP_X = 0x04,
  /* Top of range: the entry covers [previous pmpaddr, this pmpaddr). */
  PMP_TOR = 0x08,
};

struct pmp_state {
  uintptr_t addr[PMP_ENTRIES];
  uint8_t cfg[PMP_ENTRIES];
  unsigned used;
};

/* Add a range. A range costs two entries: one for each end. */
static void add_range(struct pmp_state *state, uintptr_t base, uintptr_t end, uint8_t permissions) {
  state->addr[state->used] = base >> PMP_ADDR_SHIFT;
  state->cfg[state->used] = PMP_OFF;
  state->used++;

  state->addr[state->used] = pmp_end(end);
  state->cfg[state->used] = PMP_TOR | permissions;
  state->used++;
}

/* Add a range that starts where the previous range ended, for one entry. */
static void add_adjacent(struct pmp_state *state, uintptr_t end, uint8_t permissions) {
  state->addr[state->used] = pmp_end(end);
  state->cfg[state->used] = PMP_TOR | permissions;
  state->used++;
}

/* A CSR's number is part of the instruction, so each register needs its own write. */
static void write_addresses(const struct pmp_state *state) {
  CSR_WRITE(pmpaddr0, state->addr[0]);
  CSR_WRITE(pmpaddr1, state->addr[1]);
  CSR_WRITE(pmpaddr2, state->addr[2]);
  CSR_WRITE(pmpaddr3, state->addr[3]);
  CSR_WRITE(pmpaddr4, state->addr[4]);
  CSR_WRITE(pmpaddr5, state->addr[5]);
  CSR_WRITE(pmpaddr6, state->addr[6]);
  CSR_WRITE(pmpaddr7, state->addr[7]);
  CSR_WRITE(pmpaddr8, state->addr[8]);
  CSR_WRITE(pmpaddr9, state->addr[9]);
  CSR_WRITE(pmpaddr10, state->addr[10]);
  CSR_WRITE(pmpaddr11, state->addr[11]);
  CSR_WRITE(pmpaddr12, state->addr[12]);
  CSR_WRITE(pmpaddr13, state->addr[13]);
  CSR_WRITE(pmpaddr14, state->addr[14]);
  CSR_WRITE(pmpaddr15, state->addr[15]);
}

/* Pack eight cfg bytes, starting at entry first, into one pmpcfg register. */
static uint64_t pack_cfg(const struct pmp_state *state, unsigned first) {
  uint64_t packed = 0;
  for (unsigned i = 0; i < PMP_ENTRIES_PER_CFG; i++) {
    packed |= (uint64_t)state->cfg[first + i] << (i * PMP_CFG_BITS);
  }
  return packed;
}

void pmp_enter(const struct store_path *path, struct stack_window stack, const struct lend *lends,
               unsigned lend_count, const struct store_path *shared) {
  struct pmp_state state = {0};

  /* The image: text and constants execute, data is written, neither is both. */
  add_range(&state, path->base, store_ro_end(path), PMP_R | PMP_X);
  add_adjacent(&state, store_end(path), PMP_R | PMP_W);

  /* The stack, from as deep as it has grown up to where the caller's frames begin. */
  add_range(&state, stack.low, stack.top, PMP_R | PMP_W);

  /* Code borrowed for a shared call: its text and constants, and none of its data. */
  if (shared != 0) {
    add_range(&state, shared->base, store_ro_end(shared), PMP_R | PMP_X);
  }

  /* What the caller lent for this call. */
  for (unsigned i = 0; i < lend_count; i++) {
    uint8_t permissions = PMP_R;
    if (lends[i].access == LEND_READ_WRITE) {
      permissions |= PMP_W;
    }
    add_range(&state, lends[i].base, lends[i].end, permissions);
  }

  /* Turn everything off before moving the addresses, so no stale range is live. */
  CSR_WRITE(pmpcfg0, 0);
  CSR_WRITE(pmpcfg2, 0);
  write_addresses(&state);
  CSR_WRITE(pmpcfg0, pack_cfg(&state, 0));
  CSR_WRITE(pmpcfg2, pack_cfg(&state, PMP_ENTRIES_PER_CFG));
}
