/*
 * Physical memory protection: what user mode may touch right now.
 *
 * PMP is the stand-in for the memory half of the extension. A core
 * with Xnix in silicon would check a load against the running store
 * path directly; this prototype reprograms the PMP registers on every
 * call and return, the way an operating system reloads a page table
 * on a context switch.
 */
#ifndef MONITOR_PMP_H
#define MONITOR_PMP_H

#include <stdint.h>

#include "store.h"

/* What a borrower may do with lent memory. */
enum lend_access { LEND_READ, LEND_READ_WRITE };

/* A range of memory lent to a callee for the length of one call. */
struct lend {
  uintptr_t base;
  uintptr_t end;
  enum lend_access access;
};

/*
 * QEMU's virt machine has 16 PMP entries. A store path's image takes
 * three and the stack window two, and a lend takes two.
 */
#define PMP_MAX_LENDS 4

/*
 * Let user mode reach the image of path, the stack below stack_top,
 * the lends, and nothing else.
 */
void pmp_enter(const struct store_path *path, uintptr_t stack_top, const struct lend *lends,
               unsigned lend_count);

#endif
